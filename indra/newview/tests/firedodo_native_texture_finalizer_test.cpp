// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual COPY -> COMPUTE conversion -> opaque completed token -> resident asset.
// No viewer, normal-renderer activation, CPU-pixel mirror or GPU-unsafe mutant.
#define main texture_finalizer_fixture_unused_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main
#include "../firedodo_native_texture_finalizer.h"
#include "../firedodo_native_asset_cache.h"
#include <cmath>
#include <iomanip>

namespace
{
constexpr std::uint64_t finalizerEpoch = 7301, outputId = 9101;
constexpr double numericTolerance = 1e-6;

std::vector<std::uint8_t> conversionPixels(bool next)
{
    std::vector<std::uint8_t> result{
        255,17,83,0, 127,255,157,255, 231,83,0,255,
        17,127,255,0, 255,157,231,255, 83,255,17,255};
    if (next) for (auto& value : result) value = static_cast<std::uint8_t>(255-value);
    return result;
}
SkyTextureSnapshot conversionSource(std::uint64_t revision)
{
    SkyTextureSnapshot source; source.resource = 8101; source.revision = revision;
    source.format = SkyTextureFormat::LinearRGBA8; source.filter = SkyTextureFilter::Point;
    source.lastMip = 0; SkyTextureMip mip; mip.width = 3; mip.height = 2;
    mip.bytes = conversionPixels(revision == 2); source.mips.push_back(std::move(mip));
    return source;
}

struct FinalizerState
{
    Fixture fixture;
    NativeTextureFinalizer producer;
    NativeAssetCache large, tightCache;
    Com<ID3D12Fence> postGate, copyTail, postTail;
    Com<ID3D12Device5> lossDevice;
    Com<ID3D12Fence> lossProbe;
    NativeFinalizedTexture lossN, lossN1;
    UINT64 copyTailValue = 0, postTailValue = 0, directReserved = 0;
    bool producerCreated = false, largeCreated = false, smallCreated = false, everQueued = false;
    bool closed = false;
    bool removalIssued = false;
    std::vector<Readback> readbacks;
    bool close() noexcept
    {
        if (removalIssued) return false; // Never query, signal, wait or drain after owned device removal.
        if (closed) return true;
        if (postGate && FAILED(postGate->Signal(1))) return false;
        if (!fixture.releaseGateNoThrow() || !fixture.drain()) return false;
        if (producerCreated && everQueued)
        {
            auto* copy = producer.copyQueue(); auto* post = producer.postQueue();
            if (copy && (!copyTail || FAILED(copy->Signal(copyTail.Get(), ++copyTailValue)) ||
                !waitFence(copyTail.Get(), copyTailValue))) return false;
            if (post && (!postTail || FAILED(post->Signal(postTail.Get(), ++postTailValue)) ||
                !waitFence(postTail.Get(), postTailValue))) return false;
            if (FAILED(producer.poll())) return false;
        }
        if (directReserved)
        {
            // Test-owned DIRECT reservations not submitted on a failed path
            // are resolved only by a real tail Signal after all possible uses.
            if (FAILED(fixture.direct()->Signal(fixture.consumerFence(), directReserved)) ||
                !waitFence(fixture.consumerFence(), directReserved)) return false;
            if ((largeCreated && FAILED(large.retire(directReserved))) ||
                (smallCreated && FAILED(tightCache.retire(directReserved)))) return false;
        }
        if (largeCreated) { large.clear(); largeCreated = false; }
        if (smallCreated) { tightCache.clear(); smallCreated = false; }
        if (producerCreated)
        {
            const auto start = GetTickCount64();
            for (;;)
            {
                const HRESULT hr = producer.closeNonBlocking();
                if (hr == S_OK) { producerCreated = false; break; }
                if (FAILED(hr) || GetTickCount64()-start >= 5000) return false;
                Sleep(1);
            }
        }
        closed = true; return true;
    }
};
class FinalizerOwner
{
    std::unique_ptr<FinalizerState> state = std::make_unique<FinalizerState>();
public:
    FinalizerState& get() { return *state; }
    void quarantine() noexcept { (void)state.release(); }
    ~FinalizerOwner() { if (state && !state->close()) (void)state.release(); }
};

NativeFinalizedTexture waitToken(FinalizerState& state, NativeTextureFinalizeTicket ticket)
{
    const auto start = GetTickCount64(); NativeFinalizedTexture token;
    for (;;)
    {
        need(state.producer.pump(1,1) == S_OK, "bounded finalizer pump is healthy");
        const HRESULT hr = state.producer.takeCompleted(ticket, token);
        if (hr == S_OK) { need(token.valid(), "observed producer completion mints valid token"); return token; }
        need(hr == E_PENDING && !token.valid(), "pending producer never exports an output token");
        if (GetTickCount64()-start >= 5000) throw std::runtime_error("finalizer completion timeout");
        Sleep(1);
    }
}

struct FloatOracle
{
    double maxError = 0;
    unsigned compared = 0, endpoints = 0;
};
FloatOracle compareFloatOutput(const Readback& readback, const std::vector<std::uint8_t>& reference)
{
    need(readback.footprints.size() == 1 && reference.size() == 24, "single-level NPOT float oracle shape");
    const auto& fp = readback.footprints[0];
    need(fp.Footprint.Width == 3 && fp.Footprint.Height == 2 && fp.Footprint.Format == DXGI_FORMAT_R32G32B32A32_FLOAT,
        "actual resident DEFAULT output is NPOT RGBA32F");
    const D3D12_RANGE range{0, static_cast<SIZE_T>(readback.bytes)}; void* mapped = nullptr;
    ok(readback.resource->Map(0, &range, &mapped), "map final float output after real DIRECT retirement");
    FloatOracle out; bool finite = true, endpointsExact = true, full = true;
    const auto* bytes = static_cast<const std::uint8_t*>(mapped);
    for (unsigned y = 0; y < 2; ++y) for (unsigned x = 0; x < 3; ++x) for (unsigned channel = 0; channel < 4; ++channel)
    {
        const std::size_t index = (y*3+x)*4+channel;
        float observed = 0; std::memcpy(&observed, bytes + fp.Offset + y*fp.Footprint.RowPitch + x*16+channel*4, 4);
        const float expected = static_cast<float>(static_cast<double>(reference[index])/255.0);
        finite = finite && std::isfinite(observed);
        const double error = std::abs(static_cast<double>(observed)-expected);
        if (error > out.maxError) out.maxError = error;
        full = full && error <= numericTolerance;
        if (reference[index] == 0 || reference[index] == 255)
        { ++out.endpoints; endpointsExact = endpointsExact && std::memcmp(&observed, &expected, 4) == 0; }
        ++out.compared;
    }
    const D3D12_RANGE noWrite{0,0}; readback.resource->Unmap(0, &noWrite);
    need(finite && full && out.compared == 24, "all NPOT RGBA channels match double-derived CPU float reference within1e-6");
    need(endpointsExact && out.endpoints > 0 && out.endpoints < 24, "0/255 endpoints bit-exact and intermediate values also tested");
    return out;
}

void publicationCase(FinalizerState& state, std::ostringstream& data)
{
    NativeTextureFinalizerConfig config;
    config.sourceCopy.deviceEpoch = finalizerEpoch; config.sourceCopy.slotCount = 1;
    config.sourceCopy.uploadBytes = 65536; config.sourceCopy.destinationBytes = 4*65536;
    config.sourceCopy.maxVersions = 2; config.maxJobs = 2; config.maxLiveOutputs = 4;
    config.maxOutputBytes = 4*65536;
    need(state.producer.create(state.fixture.device(), config) == S_OK, "create real bounded texture finalizer");
    state.producerCreated = true;
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.postGate)), "separate post test gate");
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.copyTail)), "separate COPY test tail");
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.postTail)), "separate COMPUTE test tail");
    NativeTextureFinalizeTicket nTicket{}, n1Ticket{};
    const NativeTextureFinalizePlan plan{};
    auto source = conversionSource(1);
    need(state.producer.enqueue(source, outputId, 1, plan, nTicket) == S_OK && nTicket.valid(),
        "declare writer and admit immutable first COPY source");
    state.everQueued = true;
    source.mips[0].bytes[0] = 0; // Caller mutation cannot change owned COPY input.
    auto n = waitToken(state, nTicket); const auto nInfo = n.info();
    need(nInfo.resource == outputId && nInfo.revision == 1 && nInfo.sourceResource == 8101 &&
        nInfo.sourceRevision == 1 && nInfo.deviceEpoch == finalizerEpoch && nInfo.width == 3 && nInfo.height == 2 &&
        nInfo.mipLevels == 1 && nInfo.format == SkyTextureFormat::LinearRGBA32F && nInfo.logicalBytes == 96 &&
        nInfo.state == D3D12_RESOURCE_STATE_COMMON && nInfo.completion.valid() &&
        nInfo.completion.timeline.kind == QueueKind::Compute && n.matchesDevice(state.fixture.device()),
        "opaque completed token binds actual conversion metadata and COMPUTE completion");
    NativeFinalizedTexture movedAgain;
    need(state.producer.takeCompleted(nTicket, movedAgain) == E_INVALIDARG && !movedAgain.valid(),
        "completed ticket is movable exactly once");
    const auto allocation = nInfo.allocationBytes;
    need(allocation >= 96, "actual allocation distinguishes padded DEFAULT residency from logical output bytes");
    NativeAssetCacheBudget big; big.maxResidentBytes = allocation*4; big.maxStagingBytes = 4096; big.maxEntries = 2;
    auto tight = big; tight.maxResidentBytes = allocation;
    need(state.large.create(state.fixture.device(), big, finalizerEpoch) == S_OK, "create resident asset destination");
    state.largeCreated = true;
    need(state.tightCache.create(state.fixture.device(), tight, finalizerEpoch) == S_OK, "create tight physical resident budget");
    state.smallCreated = true;
    state.directReserved = 1;
    NativeCachedTextureLease first{}, tightFirst{}; NativeAssetCacheCheck check{};
    need(state.large.registerFinalizedGpuTexture(n, 1, first, &check) == S_OK && first.valid(),
        "typed import accepts completed N only");
    need(state.tightCache.registerFinalizedGpuTexture(n, 1, tightFirst, &check) == S_OK && tightFirst.valid(),
        "tight cache accepts one actual output allocation");
    NativeCachedTextureLease idempotent{};
    need(state.large.registerFinalizedGpuTexture(n, 1, idempotent, &check) == S_OK && idempotent.texture == first.texture,
        "same completed publication import is idempotent");
    NativeCachedTextureLease readN{};
    need(state.large.acquireResidentTexture(outputId, 1, 1, readN, &check) == S_OK && readN.texture == n.resource(),
        "actual resident DIRECT lease for exact first output");
    state.fixture.blockConsumer();
    state.readbacks.push_back(state.fixture.copyTexture(readN.texture));
    ok(state.fixture.direct()->Signal(state.fixture.consumerFence(), 1), "DIRECT fence after real N consumer Execute");
    need(state.fixture.consumerFence()->GetCompletedValue() == 0, "actual first DIRECT consumer is blocked");
    need(state.producer.postQueue()->Wait(state.postGate.Get(), 1) == S_OK, "separate gate blocks actual post shader queue");
    auto sourceNext = conversionSource(2);
    need(state.producer.enqueue(sourceNext, outputId, 2, plan, n1Ticket) == S_OK && n1Ticket.valid(),
        "declare N+1 output writer before COPY submission");
    const auto start = GetTickCount64();
    for (;;)
    {
        need(state.producer.pump(1,1) == S_OK, "bounded pump schedules actual N+1 post work");
        const auto progress = state.producer.telemetry();
        if (progress.copy.copyCompletions == 2 && progress.postSubmissions == 2) break;
        if (GetTickCount64()-start >= 5000) throw std::runtime_error("blocked post admission timeout");
        Sleep(1);
    }
    const auto blocked = state.producer.telemetry();
    NativeFinalizedTexture pending;
    const HRESULT pendingHr = state.producer.takeCompleted(n1Ticket, pending);
    need(pendingHr == E_PENDING && !pending.valid(), "COPY done never exports unfinished shader output");
    NativeCachedTextureLease pendingImportLease = first;
    const HRESULT pendingImportHr = state.large.registerFinalizedGpuTexture(pending, 2, pendingImportLease, &check);
    need(pendingImportHr == E_INVALIDARG && !pendingImportLease.valid() && check == NativeAssetCacheCheck::InvalidArgument &&
        state.large.hasResidentTexture(outputId, 1) && !state.large.hasResidentTexture(outputId, 2),
        "actual asset import rejects empty pending token without moving published N");
    need(blocked.copy.uploadBytesInUse == 0 && blocked.copy.copyCompletions == 2 && blocked.postSubmissions == 2 &&
        blocked.postCompletions == 1, "COPY staging is free while exact second COMPUTE completion is pending");
    need(state.large.hasResidentTexture(outputId, 1) && !state.large.hasResidentTexture(outputId, 2) &&
        state.tightCache.hasResidentTexture(outputId, 1), "published N remains unchanged while N+1 writer is pending");
    NativeCachedTextureLease stillN{};
    need(state.large.acquireResidentTexture(outputId, 1, 1, stillN, &check) == S_OK && stillN.texture == readN.texture,
        "pending conversion does not replace exact N resident lease");
    ok(state.postGate->Signal(1), "release only test post gate");
    auto n1 = waitToken(state, n1Ticket); const auto n1Info = n1.info();
    need(n1Info.resource == outputId && n1Info.revision == 2 && n1Info.sourceRevision == 2 &&
        n1Info.allocationBytes == allocation && n1Info.completion.timeline == nInfo.completion.timeline &&
        n1Info.completion.value > nInfo.completion.value, "N+1 token requires its exact later finalizer completion");
    state.directReserved = 2;
    NativeCachedTextureLease rejected{};
    const HRESULT rejectHr = state.tightCache.registerFinalizedGpuTexture(n1, 2, rejected, &check);
    need(rejectHr == E_OUTOFMEMORY && !rejected.valid() &&
        state.tightCache.hasResidentTexture(outputId, 1) && !state.tightCache.hasResidentTexture(outputId, 2),
        "OLD plus NEW budget rejection leaves N published and no fake N+1 lease");
    NativeCachedTextureLease unchangedN{};
    need(state.tightCache.acquireResidentTexture(outputId, 1, 1, unchangedN, &check) == S_OK &&
        unchangedN.texture == tightFirst.texture, "failed import never moves or retires old N");
    NativeCachedTextureLease newer{}, readN1{};
    need(state.large.registerFinalizedGpuTexture(n1, 2, newer, &check) == S_OK && newer.valid() && newer.texture != readN.texture,
        "completed N+1 imports into the actual resident cache");
    need(state.large.acquireResidentTexture(outputId, 2, 2, readN1, &check) == S_OK && readN1.texture == n1.resource(),
        "actual resident DIRECT lease for converted N+1");
    state.readbacks.push_back(state.fixture.copyTexture(readN1.texture));
    ok(state.fixture.direct()->Signal(state.fixture.consumerFence(), 2), "DIRECT fence after real N+1 consumer Execute");
    n.reset(); n1.reset(); movedAgain.reset(); pending.reset();
    const auto afterTake = state.producer.telemetry();
    need(state.fixture.consumerFence()->GetCompletedValue() == 0 && afterTake.outputBytes == 2*allocation &&
        afterTake.liveOutputs == 2, "cache storage retains OLD plus NEW allocation charges after tokens/jobs are taken");
    state.fixture.releaseConsumer(); need(state.fixture.drain(), "retire actual resident DIRECT readbacks");
    need(state.fixture.consumerFence()->GetCompletedValue() >= 2 && state.fixture.consumerFence()->GetCompletedValue() != UINT64_MAX,
        "real DIRECT completion, not a producer COMPUTE scalar");
    const auto a = compareFloatOutput(state.readbacks[0], conversionPixels(false));
    const auto b = compareFloatOutput(state.readbacks[1], conversionPixels(true));
    need(state.large.retire(2) == S_OK && state.tightCache.retire(2) == S_OK, "cache observes its own actual DIRECT retirement");
    need(state.tightCache.invalidateAsset(outputId), "drop the second cache reference to old N after safe retirement");
    const auto oldRetired = state.producer.telemetry();
    need(oldRetired.outputBytes == allocation && oldRetired.liveOutputs == 1,
        "old output charge follows cache retirement rather than completed-job removal");
    need(state.large.invalidateAsset(outputId), "invalidate final safely retired output");
    const auto allRetired = state.producer.telemetry();
    need(allRetired.outputBytes == 0 && allRetired.liveOutputs == 0, "final cache invalidation releases all output charges without recycling leak");
    const auto maxError = (std::max)(a.maxError, b.maxError);
    need(state.close(), "all producer and resident consumer owners close safely");
    data << std::setprecision(17)
        << ",\"publication_case\":{\"completed\":true,\"width\":3,\"height\":2,\"float_channels_per_output\":24,\"output_oracles\":2"
        << ",\"pending_take_i32\":" << static_cast<std::int32_t>(pendingHr)
        << ",\"pending_import_i32\":" << static_cast<std::int32_t>(pendingImportHr)
        << ",\"budget_reject_i32\":" << static_cast<std::int32_t>(rejectHr)
        << ",\"n_revision\":1,\"n1_revision\":2,\"logical_output_bytes\":96,\"one_allocation_bytes\":" << allocation
        << ",\"charged_old_and_new\":" << afterTake.outputBytes << ",\"charged_new_only\":" << oldRetired.outputBytes
        << ",\"charged_after_final_invalidation\":" << allRetired.outputBytes
        << ",\"numeric_tolerance\":" << numericTolerance << ",\"max_abs_error\":" << maxError
        << ",\"copy_done_post_blocked\":true,\"source_staging_free\":true,\"pending_token_empty\":true,\"prior_n_preserved\":true"
        << ",\"pending_import_rejected_before_publication\":true"
        << ",\"actual_post_dispatch\":true,\"typed_import_succeeded\":true,\"budget_reject_preserves_n\":true"
        << ",\"both_float_outputs_match_reference\":true,\"endpoint_values_bit_exact\":true,\"contains_midrange_source\":true"
        << ",\"direct_consumer_pending_holds_output\":true,\"cache_storage_holds_charge_after_take\":true"
        << ",\"retirement_releases_old_charge\":true,\"final_invalidation_releases_all_charge\":true,\"source_texture_read_only\":true,\"safe_cleanup\":true}";
}

void beginLifecycle(FinalizerState& state)
{
    need(state.closed && !state.producerCreated, "previous producer was explicitly closed before next independent lifecycle case");
    state.closed = false; state.everQueued = false; state.directReserved = 0;
    state.copyTailValue = state.postTailValue = 0;
    NativeTextureFinalizerConfig config;
    config.sourceCopy.deviceEpoch = finalizerEpoch; config.sourceCopy.slotCount = 1;
    config.sourceCopy.uploadBytes = 65536; config.sourceCopy.destinationBytes = 4*65536;
    config.sourceCopy.maxVersions = 2; config.maxJobs = 1; config.maxLiveOutputs = 1;
    config.maxOutputBytes = 2*65536;
    need(state.producer.create(state.fixture.device(), config) == S_OK, "create separate lifecycle producer context");
    state.producerCreated = true;
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.postGate)), "fresh lifecycle post gate");
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.copyTail)), "fresh lifecycle COPY tail");
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.postTail)), "fresh lifecycle post tail");
}
NativeTextureFinalizeTicket enqueueLifecycle(FinalizerState& state, std::uint64_t revision)
{
    NativeTextureFinalizeTicket ticket{};
    need(state.producer.enqueue(conversionSource(1), outputId+1, revision, {}, ticket) == S_OK && ticket.valid(),
        "admit independent lifecycle source and declared output writer");
    state.everQueued = true; return ticket;
}
NativeTextureFinalizeTicket blockPostLifecycle(FinalizerState& state)
{
    ok(state.producer.postQueue()->Wait(state.postGate.Get(), 1), "test-only gate blocks lifecycle post execution");
    const auto ticket = enqueueLifecycle(state, 1); const auto start = GetTickCount64();
    for (;;)
    {
        need(state.producer.pump(1,1) == S_OK, "schedule actual post list and exclusive seal before cancel/close");
        const auto t = state.producer.telemetry();
        if (t.copy.copyCompletions == 1 && t.postSubmissions == 1)
        {
            need(t.postCompletions == 0 && t.outputBytes > 0 && t.copy.residentDestinationBytes > 0 &&
                t.copy.uploadBytesInUse == 0, "actual submitted COMPUTE is pending with source/output owned and staging free");
            return ticket;
        }
        if (GetTickCount64()-start >= 5000) throw std::runtime_error("lifecycle post admission timeout");
        Sleep(1);
    }
}
void releasePostAndDrain(FinalizerState& state)
{
    ok(state.postGate->Signal(1), "release only lifecycle test gate");
    ok(state.producer.postQueue()->Signal(state.postTail.Get(), ++state.postTailValue), "separate actual lifecycle COMPUTE tail");
    need(waitFence(state.postTail.Get(), state.postTailValue), "actual lifecycle COMPUTE commands retired without signaling producer fence externally");
}
void observePostRetirement(FinalizerState& state)
{
    const auto start = GetTickCount64();
    for (;;)
    {
        need(state.producer.poll() == S_OK, "observe exact component post completion without admission");
        if (state.producer.telemetry().postCompletions == 1) return;
        if (GetTickCount64()-start >= 5000) throw std::runtime_error("component post observation timeout");
        Sleep(1);
    }
}
std::string preExecuteCancel(FinalizerState& state)
{
    beginLifecycle(state);
    const auto first = enqueueLifecycle(state, 1);
    need(state.producer.cancel(first) == S_OK, "pre-execute cancel removes unsent COPY and declared writer");
    const auto beforeAny = state.producer.telemetry();
    need(beforeAny.copy.copySubmissions == 0 && beforeAny.postSubmissions == 0 && beforeAny.outputBytes == 0 &&
        beforeAny.liveJobs == 0 && beforeAny.copy.uploadBytesInUse == 0, "pre-execute cancel frees only never-executed ownership");
    const auto second = enqueueLifecycle(state, 2); const auto start = GetTickCount64();
    for (;;)
    {
        need(state.producer.pump(1,0) == S_OK, "COPY-only phase never admits post work");
        if (state.producer.telemetry().copy.copyCompletions == 1) break;
        if (GetTickCount64()-start >= 5000) throw std::runtime_error("COPY-only cancellation timeout");
        Sleep(1);
    }
    for (unsigned n = 0; n < 3; ++n) need(state.producer.poll() == S_OK, "poll observes without hidden post Execute");
    need(state.producer.telemetry().postSubmissions == 0, "poll must not admit shader work");
    need(state.producer.cancel(second) == S_OK, "cancel COPY-complete source before post Execute");
    NativeFinalizedTexture empty;
    need(state.producer.takeCompleted(second, empty) == E_INVALIDARG && !empty.valid(), "cancelled unexecuted writer cannot mint token");
    const auto after = state.producer.telemetry();
    need(after.cancelledBeforePost == 2 && after.postSubmissions == 0 && after.copy.copySubmissions == 1 &&
        after.outputBytes == 0 && after.liveOutputs == 0 && after.liveJobs == 0, "both pre-post cancellation routes release safe owners");
    need(state.close(), "pre-execute case closes normally");
    return "{\"name\":\"pre_execute_cancel\",\"completed\":true,\"before_any_execute_cancelled\":true,"
        "\"copy_complete_before_post_cancelled\":true,\"poll_no_admission\":true,\"cancelled_before_post\":2,"
        "\"copy_submissions\":1,\"post_submissions\":0,\"output_bytes_after\":0,\"safe_close\":true}";
}
std::string postExecuteCancel(FinalizerState& state)
{
    beginLifecycle(state); const auto ticket = blockPostLifecycle(state);
    const auto before = state.producer.telemetry();
    const HRESULT cancelHr = state.producer.cancel(ticket); NativeFinalizedTexture empty;
    const HRESULT takeHr = state.producer.takeCompleted(ticket, empty);
    need(cancelHr == S_FALSE && takeHr == E_ABORT && !empty.valid(), "post-execute cancel withdraws intent but retains pending GPU work");
    need(state.producer.poll() == S_OK, "observe still-blocked cancelled post");
    const auto held = state.producer.telemetry();
    need(held.outputBytes == before.outputBytes && held.liveOutputs == 1 &&
        held.copy.residentDestinationBytes == before.copy.residentDestinationBytes && held.copy.liveVersions == 1 &&
        held.postSubmissions == 1 && held.postCompletions == 0, "cancel cannot reclaim submitted source/output before exact post fence");
    releasePostAndDrain(state); observePostRetirement(state);
    const auto after = state.producer.telemetry();
    need(after.outputBytes == 0 && after.liveOutputs == 0 && after.liveJobs == 0 &&
        after.copy.residentDestinationBytes == 0 && after.copy.liveVersions == 0 &&
        after.postCompletions == 1 && after.cancelledAfterPost == 1, "cancel releases only after actual post retirement");
    need(state.producer.takeCompleted(ticket, empty) == E_INVALIDARG && !empty.valid(), "retired cancelled post never becomes a completed asset");
    need(state.close(), "post-cancel case closes normally");
    std::ostringstream out;
    out << "{\"name\":\"post_execute_cancel\",\"completed\":true,\"cancel_i32\":" << static_cast<std::int32_t>(cancelHr)
        << ",\"take_i32\":" << static_cast<std::int32_t>(takeHr) << ",\"output_bytes_held\":" << held.outputBytes
        << ",\"source_bytes_held\":" << held.copy.residentDestinationBytes
        << ",\"post_submissions\":1,\"post_completions_before\":0,\"post_completions_after\":1,\"output_bytes_after\":0,"
        "\"source_bytes_after\":0,\"cancelled_after_post\":1,\"actual_tail_retired\":true,\"no_completed_asset\":true,\"safe_close\":true}";
    return out.str();
}
std::string closePending(FinalizerState& state)
{
    beginLifecycle(state); const auto ticket = blockPostLifecycle(state);
    const auto before = state.producer.telemetry();
    for (unsigned n = 0; n < 3; ++n) need(state.producer.closeNonBlocking() == S_FALSE, "close-pending retries never report S_OK while shader is blocked");
    NativeFinalizedTexture empty;
    need(state.producer.takeCompleted(ticket, empty) == E_ABORT && !empty.valid(), "closing producer never exports a pending output");
    const auto held = state.producer.telemetry();
    need(held.closing && !held.poisoned && held.outputBytes == before.outputBytes && held.liveOutputs == 1 &&
        held.copy.residentDestinationBytes == before.copy.residentDestinationBytes && held.postSubmissions == 1 &&
        held.postCompletions == 0 && held.cancelledAfterPost == 1, "repeated close retains both GPU owners without repeated cancellation");
    releasePostAndDrain(state); observePostRetirement(state);
    const auto after = state.producer.telemetry();
    need(after.outputBytes == 0 && after.liveOutputs == 0 && after.liveJobs == 0 && after.postCompletions == 1 &&
        after.copy.residentDestinationBytes == 0 && after.copy.liveVersions == 0,
        "closing output and source are released only after real post completion");
    const HRESULT closed = state.producer.closeNonBlocking();
    need(closed == S_OK, "close succeeds after exact submitted work retires"); state.producerCreated = false;
    need(state.producer.closeNonBlocking() == S_OK && state.close(), "duplicate final close is harmless");
    std::ostringstream out;
    out << "{\"name\":\"close_pending\",\"completed\":true,\"blocked_close_i32\":[1,1,1],\"take_i32\":-2147467260,"
        "\"output_bytes_held\":" << held.outputBytes << ",\"source_bytes_held\":" << held.copy.residentDestinationBytes
        << ",\"cancelled_after_post\":1,\"post_completions_after\":1,\"output_bytes_after\":0,\"source_bytes_after\":0,\"closed_i32\":"
        << static_cast<std::int32_t>(closed) << ",\"actual_tail_retired\":true,\"safe_close\":true}";
    return out.str();
}
std::string explicitPoison(FinalizerState& state)
{
    beginLifecycle(state); const auto ticket = blockPostLifecycle(state); const auto before = state.producer.telemetry();
    state.producer.poisonUncertainSubmission(E_ABORT); state.producer.poisonUncertainSubmission(E_FAIL);
    NativeFinalizedTexture empty;
    const HRESULT pollHr = state.producer.poll(), takeHr = state.producer.takeCompleted(ticket, empty);
    const HRESULT closeHr = state.producer.closeNonBlocking();
    need(pollHr == E_ABORT && takeHr == E_ABORT && closeHr == E_ABORT && !empty.valid() &&
        state.producer.failureReason() == E_ABORT, "explicit poison preserves first failure and refuses publication/close");
    releasePostAndDrain(state); const auto after = state.producer.telemetry();
    need(after.poisoned && after.outputBytes == before.outputBytes && after.liveOutputs == 1 &&
        after.copy.residentDestinationBytes == before.copy.residentDestinationBytes && after.copy.liveVersions == 1 &&
        after.postSubmissions == 1 && after.postCompletions == 0 && state.producer.poll() == E_ABORT,
        "terminal poison does not invent observation or reclaim ownership after test tail");
    need(state.fixture.device()->GetDeviceRemovedReason() == S_OK, "explicit policy poison is not actual device removal");
    std::ostringstream out;
    out << "{\"name\":\"explicit_poison\",\"completed\":true,\"poll_i32\":" << static_cast<std::int32_t>(pollHr)
        << ",\"take_i32\":" << static_cast<std::int32_t>(takeHr) << ",\"close_i32\":" << static_cast<std::int32_t>(closeHr)
        << ",\"output_bytes_before\":" << before.outputBytes << ",\"output_bytes_after\":" << after.outputBytes
        << ",\"source_bytes_before\":" << before.copy.residentDestinationBytes << ",\"source_bytes_after\":" << after.copy.residentDestinationBytes
        << ",\"post_submissions\":1,\"post_completions_after\":0,\"actual_tail_retired\":true,\"first_failure_preserved\":true,"
        "\"publication_refused\":true,\"policy_poison_only\":true,\"device_removed\":false}";
    return out.str();
}
void lifecycleCases(FinalizerState& state, std::ostringstream& data)
{
    const auto pre = preExecuteCancel(state), post = postExecuteCancel(state), close = closePending(state), poison = explicitPoison(state);
    data << ",\"lifecycle_cases\":[" << pre << ',' << post << ',' << close << ',' << poison << ']';
}

void cacheLossCase(FinalizerOwner& owner, FinalizerState& state, std::ostringstream& data)
{
    NativeTextureFinalizerConfig config;
    config.sourceCopy.deviceEpoch = finalizerEpoch; config.sourceCopy.slotCount = 1;
    config.sourceCopy.uploadBytes = 65536; config.sourceCopy.destinationBytes = 4*65536;
    config.sourceCopy.maxVersions = 2; config.maxJobs = 2; config.maxLiveOutputs = 2; config.maxOutputBytes = 4*65536;
    need(state.producer.create(state.fixture.device(), config) == S_OK, "loss child creates its own finalizer");
    state.producerCreated = true;
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.copyTail)), "loss child COPY tail");
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.postTail)), "loss child post tail");
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.lossProbe)), "loss child monitored fresh probe");
    NativeTextureFinalizeTicket a{}, b{};
    need(state.producer.enqueue(conversionSource(1), outputId, 1, {}, a) == S_OK, "loss child declares first real conversion");
    state.everQueued = true; state.lossN = waitToken(state, a);
    const auto nInfo = state.lossN.info();
    NativeAssetCacheBudget budget; budget.maxResidentBytes = nInfo.allocationBytes*4;
    budget.maxStagingBytes = 4096; budget.maxEntries = 2;
    need(state.large.create(state.fixture.device(), budget, finalizerEpoch) == S_OK, "loss child creates healthy asset cache");
    state.largeCreated = true; state.directReserved = 1;
    NativeCachedTextureLease published{}, use{}; NativeAssetCacheCheck check{};
    need(state.large.registerFinalizedGpuTexture(state.lossN, 1, published, &check) == S_OK && published.valid(),
        "cache N is genuinely ready before owned removal");
    need(state.large.acquireResidentTexture(outputId, 1, 1, use, &check) == S_OK, "loss child actual resident DIRECT use");
    state.readbacks.push_back(state.fixture.copyTexture(use.texture));
    ok(state.fixture.direct()->Signal(state.fixture.consumerFence(), 1), "loss child DIRECT signal after actual Execute");
    need(state.producer.enqueue(conversionSource(2), outputId, 2, {}, b) == S_OK, "loss child declares second real conversion");
    state.lossN1 = waitToken(state, b); const auto n1Info = state.lossN1.info();
    need(state.fixture.drain() && waitFence(state.fixture.consumerFence(), 1), "all loss child DIRECT traffic retired before removal");
    (void)compareFloatOutput(state.readbacks[0], conversionPixels(false));
    ok(state.producer.copyQueue()->Signal(state.copyTail.Get(), ++state.copyTailValue), "loss child pre-removal COPY tail");
    need(waitFence(state.copyTail.Get(), state.copyTailValue), "loss child COPY fully drained before removal");
    ok(state.producer.postQueue()->Signal(state.postTail.Get(), ++state.postTailValue), "loss child pre-removal post tail");
    need(waitFence(state.postTail.Get(), state.postTailValue) && state.producer.poll() == S_OK,
        "loss child post fully drained and observed before removal");
    need(state.large.retire(1) == S_OK, "loss child cache observes actual DIRECT completion before loss");
    const auto before = state.producer.telemetry(); // All GPU queries happen while healthy.
    const auto cacheBefore = state.large.queryResidency();
    const auto consumerBefore = state.large.textureMaxConsumerFenceValue(outputId);
    const HRESULT reasonBefore = state.fixture.device()->GetDeviceRemovedReason();
    const auto probeBefore = state.lossProbe->GetCompletedValue();
    need(reasonBefore == S_OK && probeBefore == 0 && state.large.hasResidentTexture(outputId, 1) &&
        consumerBefore == 1 && state.lossN.valid() && state.lossN1.valid() && !state.lossN.samePublication(state.lossN1) &&
        before.copy.copySubmissions == 2 && before.copy.copyCompletions == 2 && before.copy.uploadBytesInUse == 0 &&
        before.postSubmissions == 2 && before.postCompletions == 2 && before.liveJobs == 0 &&
        before.outputBytes == nInfo.allocationBytes+n1Info.allocationBytes && cacheBefore.uniqueGpuResidentBytes == nInfo.allocationBytes,
        "pre-loss completed token/cache/traffic and allocation witnesses are genuine");
    need(checkDebug(state.fixture.info()) == 0, "loss child healthy pre-removal diagnostics are clean");
    // EVERY GPU/COM owner including Device5, probe, both tokens and the cache
    // is now retained in this State. No unwinding cleanup can run after removal.
    state.removalIssued = true;
    owner.quarantine();
    state.lossDevice->RemoveDevice();
    const auto start = GetTickCount64(); HRESULT actualReason = S_OK; UINT64 probeAfter = 0;
    do
    {
        actualReason = state.fixture.device()->GetDeviceRemovedReason();
        probeAfter = state.lossProbe->GetCompletedValue();
        if (FAILED(actualReason) && probeAfter == UINT64_MAX) break;
        Sleep(1); // Bounded observation only; no queue Wait/Signal or tail drain.
    } while (GetTickCount64()-start < 5000);
    need(FAILED(actualReason) && probeAfter == UINT64_MAX, "owned Device5 removal produces actual failed reason and monitored MAX");
    NativeCachedTextureLease rejected{}, afterUse{};
    const HRESULT importHr = state.large.registerFinalizedGpuTexture(state.lossN1, 2, rejected, &check);
    need(importHr == actualReason && check == NativeAssetCacheCheck::Poisoned && !rejected.valid() && state.large.poisoned(),
        "typed import latches actual device health failure and returns no lease");
    const HRESULT producerPollHr = state.producer.poll();
    const HRESULT producerFailure = state.producer.failureReason();
    NativeFinalizedTexture noNewToken;
    const HRESULT producerTakeHr = state.producer.takeCompleted(b, noNewToken);
    need(producerPollHr == actualReason && producerFailure == actualReason && producerTakeHr == actualReason &&
        !noNewToken.valid(), "finalizer observation forwards actual NativeCopyQueue device loss and cannot mint a token");
    const bool residentAfter = state.large.hasResidentTexture(outputId, 1);
    const HRESULT acquireHr = state.large.acquireResidentTexture(outputId, 1, 2, afterUse, &check);
    const HRESULT retireHr = state.large.retire(1);
    const auto consumerAfter = state.large.textureMaxConsumerFenceValue(outputId);
    const bool tokensValid = state.lossN.valid() && state.lossN1.valid();
    const auto nAllocationAfter = state.lossN.info().allocationBytes, n1AllocationAfter = state.lossN1.info().allocationBytes;
    need(!residentAfter && acquireHr == E_UNEXPECTED && retireHr == E_UNEXPECTED &&
        check == NativeAssetCacheCheck::Poisoned && !afterUse.valid(), "poisoned cache cannot expose old N as usable after loss");
    need(consumerAfter == consumerBefore && tokensValid && nAllocationAfter == nInfo.allocationBytes &&
        n1AllocationAfter == n1Info.allocationBytes, "terminal retention preserves N entry and both historical completed token charges");
    data << ",\"cache_loss\":{\"completed\":true,\"removal_calls\":1,\"owner_quarantined_before_removal\":true"
        << ",\"all_traffic_drained_before_removal\":true,\"no_post_loss_execute_wait_signal_drain\":true"
        << ",\"reason_before_i32\":" << static_cast<std::int32_t>(reasonBefore)
        << ",\"reason_after_i32\":" << static_cast<std::int32_t>(actualReason)
        << ",\"probe_before\":" << probeBefore << ",\"probe_after\":" << probeAfter
        << ",\"first_import_i32\":" << static_cast<std::int32_t>(importHr)
        << ",\"producer_poll_i32\":" << static_cast<std::int32_t>(producerPollHr)
        << ",\"producer_failure_i32\":" << static_cast<std::int32_t>(producerFailure)
        << ",\"producer_take_i32\":" << static_cast<std::int32_t>(producerTakeHr) << ",\"no_new_producer_token\":true"
        << ",\"acquire_i32\":" << static_cast<std::int32_t>(acquireHr) << ",\"retire_i32\":" << static_cast<std::int32_t>(retireHr)
        << ",\"cache_poisoned\":true,\"resident_after\":false,\"no_after_loss_lease\":true"
        << ",\"consumer_value_before\":" << consumerBefore << ",\"consumer_value_after\":" << consumerAfter
        << ",\"historical_tokens_valid\":true,\"n_allocation_before\":" << nInfo.allocationBytes
        << ",\"n_allocation_after\":" << nAllocationAfter << ",\"n1_allocation_before\":" << n1Info.allocationBytes
        << ",\"n1_allocation_after\":" << n1AllocationAfter << ",\"budget_before_loss\":" << before.outputBytes
        << ",\"cache_resident_bytes_before_loss\":" << cacheBefore.uniqueGpuResidentBytes
        << ",\"aggregate_budget_after_loss_not_measured\":true,\"in_process_recovery_qualified\":false,\"physical_reset\":false}";
}

void removalDiagnostics(ID3D12InfoQueue* info, bool gbv)
{
    need(info->GetNumMessagesDiscardedByMessageCountLimit() == 0, "no discarded owned-removal diagnostics");
    unsigned removals = 0;
    for (UINT64 n = 0; n < info->GetNumStoredMessages(); ++n)
    {
        SIZE_T size = 0; ok(info->GetMessage(n, nullptr, &size), "removal diagnostic size");
        std::vector<std::uint8_t> bytes(size); auto* m = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        ok(info->GetMessage(n, m, &size), "removal diagnostic bytes");
        const auto id = static_cast<unsigned>(m->ID), severity = static_cast<unsigned>(m->Severity);
        need(severity == 4 && (id == 234 || (gbv && id == 1016)), "only actual owned RemoveDevice MESSAGE234 and GBV startup1016 are allowed");
        if (id == 234) ++removals;
    }
    need(removals == 1, "exactly one intentional owned-removal diagnostic");
}

void finalizerDiagnostics(ID3D12InfoQueue* info, std::ostringstream& data)
{
    unsigned errors = 0, corruptions = 0, warnings = 0;
    data << ",\"debug\":{\"discarded\":" << info->GetNumMessagesDiscardedByMessageCountLimit() << ",\"messages\":[";
    for (UINT64 n = 0; n < info->GetNumStoredMessages(); ++n)
    {
        SIZE_T size = 0; ok(info->GetMessage(n, nullptr, &size), "actual debug size");
        std::vector<std::uint8_t> bytes(size); auto* m = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        ok(info->GetMessage(n, m, &size), "actual debug message");
        if (n) data << ',';
        data << "{\"id\":" << static_cast<unsigned>(m->ID) << ",\"severity\":" << static_cast<unsigned>(m->Severity)
            << ",\"description\":" << quote(m->pDescription ? m->pDescription : "") << '}';
        errors += m->Severity == D3D12_MESSAGE_SEVERITY_ERROR;
        corruptions += m->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION;
        warnings += m->Severity == D3D12_MESSAGE_SEVERITY_WARNING;
    }
    data << "],\"errors\":" << errors << ",\"corruptions\":" << corruptions << ",\"warnings\":" << warnings << '}';
}
}

int main(int argc, char** argv)
{
    std::filesystem::path output; bool gbv = false, cacheLossOnly = false, injectRemoval = false;
    for (int n = 1; n < argc; ++n)
    {
        const std::string arg = argv[n];
        if (arg == "--output" && n+1 < argc) output = std::filesystem::u8path(argv[++n]);
        else if (arg == "--gpu-validation") gbv = true;
        else if (arg == "--cache-loss-only") cacheLossOnly = true;
        else if (arg == "--inject-owned-device-removal") injectRemoval = true;
        else return 2;
    }
    if (cacheLossOnly != injectRemoval || output.empty() || std::filesystem::exists(output) ||
        !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string adapter, failure, status = "FAIL"; int code = 1; std::ostringstream data;
    try
    {
        FinalizerOwner owner; auto& state = owner.get();
        if (!state.fixture.initialize(gbv, adapter)) { status = "NOT_RUN"; code = 77; failure = "Hardware/debug/validation unavailable"; }
        else if (cacheLossOnly)
        {
            if (FAILED(state.fixture.device()->QueryInterface(IID_PPV_ARGS(&state.lossDevice))))
            { status = "NOT_RUN"; code = 77; failure = "Owned-device injection requires Device5"; }
            else
            {
                try { cacheLossCase(owner, state, data); }
                catch (...) { finalizerDiagnostics(state.fixture.info(), data); throw; }
                finalizerDiagnostics(state.fixture.info(), data);
                removalDiagnostics(state.fixture.info(), gbv); status = "PASS"; code = 0;
            }
        }
        else
        {
            try { publicationCase(state, data); lifecycleCases(state, data); }
            catch (...) { finalizerDiagnostics(state.fixture.info(), data); throw; }
            finalizerDiagnostics(state.fixture.info(), data);
            need(checkDebug(state.fixture.info()) == 0, "no finalizer validation warnings");
            owner.quarantine(); // Intentional terminal poison retains the ENTIRE final case State to process exit.
            data << ",\"poison_owner_quarantined\":true";
            status = "PASS"; code = 0;
        }
    }
    catch (const std::exception& error) { failure = error.what(); }
    const auto report = "{\"schema\":" + quote(cacheLossOnly ? "firedodo-native-finalizer-cache-loss-gpu-v1" : "firedodo-native-texture-finalizer-gpu-v1") + ",\"status\":" + quote(status) +
        ",\"adapter\":" + quote(adapter) + ",\"checks\":" + std::to_string(checks) + ",\"gpu_validation\":" +
        (gbv ? "true" : "false") + ",\"failure\":" + quote(failure) +
        ",\"process_id\":" + std::to_string(GetCurrentProcessId()) +
        ",\"viewer_contact\":false,\"normal_viewer_activation\":false" + data.str() + "}\n";
    try { writeNew(output, report); } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
    std::cout << report; return code;
}
