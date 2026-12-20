// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Real public inbox/COPY-cache -> retained Once -> private mip session -> raster.
// Public inbox has one COPY-cache consumer. Extra private COPY is intentional.
#define FIREDODO_GEOMETRY_COPY_TEST_HOOKS
#define main firedodo_finalized_once_reference_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main
#include "../firedodo_native_retained_once_renderer.h"
#include "../firedodo_native_finalized_once_textures.h"
#include <cmath>

namespace
{
constexpr std::uint64_t epoch = 73, ownerId = 991;
constexpr unsigned expectedRasterRecords = 7, expectedClearWarnings = expectedRasterRecords*3;
struct OnceState
{
    TestState actual;
    std::vector<std::unique_ptr<RetainedGrassOnceJob>> jobs;
    std::vector<Com<ID3D12Fence>> geometryGates, postGates;
    unsigned rasterRecords = 0;
    bool terminal() const noexcept
    {
        for (const auto& job : jobs)
        {
            if (job->renderer() && job->renderer()->poisoned()) return true;
            const auto* textures = job->finalizedTextures();
            if (textures && FAILED(textures->failureReason())) return true;
        }
        // Only query public health after every private known-terminal latch.
        return actual.cacheCreated && FAILED(actual.cache.failureReason());
    }
    bool close() noexcept
    {
        if (terminal()) return false;
        for (const auto& gate : geometryGates) if (FAILED(gate->Signal(1))) return false;
        for (const auto& gate : postGates) if (FAILED(gate->Signal(1))) return false;
        if (!actual.fixture.releaseGateNoThrow() || !actual.fixture.drain()) return false;
        for (const auto& renderer : actual.renderers) if (renderer->ready() != S_OK) return false;
        const auto start = GetTickCount64();
        for (const auto& job : jobs) for (;;)
        {
            const HRESULT hr = job->closeNonBlocking(); if (hr == S_OK) break;
            if (FAILED(hr) || GetTickCount64()-start >= 5000) return false; Sleep(1);
        }
        actual.renderers.clear();
        if (actual.cacheCreated) for (;;)
        {
            const HRESULT hr = actual.cache.closeNonBlocking();
            if (hr == S_OK) { actual.cacheCreated = false; break; }
            if (FAILED(hr) || GetTickCount64()-start >= 5000) return false; Sleep(1);
        }
        return true;
    }
};
class OnceOwner
{
    std::unique_ptr<OnceState> state = std::make_unique<OnceState>();
public:
    OnceState& get() { return *state; }
    void quarantine() noexcept { (void)state.release(); }
    ~OnceOwner() { if (state && !state->close()) (void)state.release(); }
};
void createPublicCache(OnceState& state)
{
    NativeCopyTextureCacheConfig config; config.slotCount = 1; config.uploadBytes = 8192;
    config.destinationBytes = 32*65536; config.cpuBytes = 4096; config.maxEntries = 16; config.maxVersions = 32;
    need(state.actual.cache.create(state.actual.fixture.device(),state.actual.fixture.direct(),epoch,state.actual.inbox,config) == S_OK,
        "public inbox has exactly the existing authoritative COPY-cache consumer");
    state.actual.cacheCreated = true; state.actual.inbox.configure(true,epoch);
    need(state.actual.cache.pump(1,0) == S_OK,"consume public initial reset without COPY admission");
}
SkyTextureSnapshot publicTexture(OnceState& state, SkyTextureWrap wrap = SkyTextureWrap::Repeat,
    SkyTextureFilter filter = SkyTextureFilter::Point)
{
    const auto resource = ViewerTextureInbox::allocateResourceToken();
    std::vector<std::uint8_t> pixels{0,0,255,0,255,0,0,255,0,255,0,0,255,255,0,255};
    auto prepared = state.actual.inbox.prepareRaw(resource,pixels.data(),pixels.size(),2,2,4);
    need(bool(prepared),"prepare actual public endpoint CPU pixels"); std::fill(pixels.begin(),pixels.end(),std::uint8_t{0});
    need(state.actual.inbox.publish(std::move(prepared)),"successful public payload publication owns bytes independently");
    auto source = waitPublished(state.actual,resource); source.u = source.v = wrap; source.filter = filter; return source;
}
SkyTextureSnapshot cpuFloat(const SkyTextureSnapshot& source)
{
    SkyTextureSnapshot out = source; out.format = SkyTextureFormat::LinearRGBA32F; out.mips.clear();
    SkyTextureMip mip; mip.width = mip.height = 2; mip.bytes.resize(16*sizeof(float)); bool exact = true;
    for (std::size_t n = 0; n < 16; ++n)
    {
        const auto byte = source.mips[0].bytes[n]; const float value = static_cast<float>(byte)/255.f;
        exact = exact && (byte == 0 || byte == 255) && (value == 0.f || value == 1.f);
        std::memcpy(mip.bytes.data()+n*sizeof(float),&value,sizeof(float));
    }
    out.mips.push_back(std::move(mip)); need(exact && out.validate() == SkyTextureCheck::Ready,"independent CPU float endpoint reference is exact"); return out;
}
GrassSnapshot scene(const SkyTextureSnapshot& texture, std::uint64_t revision, std::uint64_t sourceEpoch = epoch)
{
    std::array<std::array<GrassVertex,4>,2> vertices{}; std::array<GrassDrawSource,2> draws{};
    const std::array<std::uint32_t,6> indices{0,2,1,2,3,1};
    for (unsigned n = 0; n < 2; ++n)
    {
        const float left = n ? .1f : -.9f, right = n ? .9f : -.1f; auto& quad = vertices[n];
        quad[0].position = {left,-.65f,.5f}; quad[1].position = {left,.65f,.5f};
        quad[2].position = {right,-.65f,.5f}; quad[3].position = {right,.65f,.5f};
        quad[0].uv = {-.25f,1.25f}; quad[1].uv = {-.25f,-.25f}; quad[2].uv = {1.25f,1.25f}; quad[3].uv = {1.25f,-.25f};
        for (auto& vertex : quad) { vertex.normal = {0,0,1}; vertex.color = {128,255,64,255}; }
        auto& draw = draws[n]; draw.resource = 1001+n; draw.revision = revision; draw.vertices = quad.data(); draw.vertexCount = 4;
        draw.indices = indices.data(); draw.indexCount = 6; draw.texture = &texture;
    }
    GrassSnapshot out; need(out.capture({40,sourceEpoch,ownerId,revision},draws.data(),draws.size()) == GrassCheck::Ready,
        "source packet uses actual backend epoch, captured sampler, visible geometry and clear background"); return out;
}
GrassFrameView sceneView()
{
    auto out = camera(); out.matrices.push_back(out.matrices.front()); return out;
}
RetainedOnceKey key(std::uint64_t id, NativeOnceKind kind = NativeOnceKind::Grass)
{ return {id,ownerId,epoch,kind}; }
RetainedGrassOnceJob& accept(OnceState& state, RetainedOnceKey id, const SkyTextureSnapshot& texture,
    bool mips = true, const TerrainLightingParameters* lighting = nullptr)
{
    auto owned = std::make_unique<RetainedGrassOnceJob>(); auto& job = *owned; state.jobs.push_back(std::move(owned));
    const auto source = scene(texture,id.requestId); const auto view = sceneView();
    need(job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,
        id,40,41,160,2,source,view,lighting,nullptr,mips,nullptr) == S_OK,"real production Once Job accepts COPY-cache frozen source and selected mip mode");
    need(job.request() && job.request()->source() && job.request()->source()->identity().epoch == epoch &&
        job.stats().textureMipsRequested == mips && (job.finalizedTextures() != nullptr) == mips,"Once retains explicit frozen source epoch and mode");
    if (mips) need(!job.request()->texturesForAdoption()->created() && state.actual.cache.queue().telemetry().consumerHolds == 0,
        "finalized mode releases unused early public COPY texture leases before private mip session");
    return job;
}
NativeOnceResult poll(OnceState& state, RetainedGrassOnceJob& job, RetainedOnceKey id, std::uint64_t frame)
{
    state.actual.fixture.markExternalExecutionPossible(); return job.poll(id,epoch,frame);
}
Com<ID3D12Fence> geometryGate(OnceState& state, RetainedGrassOnceJob& job)
{
    Com<ID3D12Fence> gate; ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)),"fresh geometry COPY test gate");
    state.geometryGates.push_back(gate); auto* queue = job.request()->geometry()->copyQueueForTesting();
    need(queue && queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_COPY,"actual request geometry COPY owner exposed only for bounded test gate");
    ok(queue->Wait(gate.Get(),1),"hold real geometry COPY behind separate test fence"); return gate;
}
Com<ID3D12Fence> postGate(OnceState& state, RetainedGrassOnceJob& job)
{
    Com<ID3D12Fence> gate; ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)),"fresh private post test gate");
    state.postGates.push_back(gate); ok(job.finalizedTextures()->postQueue()->Wait(gate.Get(),1),"hold actual private COMPUTE work behind independent gate"); return gate;
}
void closeJob(RetainedGrassOnceJob& job)
{
    const auto start = GetTickCount64();
    for (;;)
    {
        const HRESULT hr = job.closeNonBlocking(); if (hr == S_OK) break;
        if (FAILED(hr) || GetTickCount64()-start >= 5000) throw std::runtime_error("real Once close timeout/failure"); Sleep(1);
    }
    need(!job.created(),"safe close destroys renderer/session before retained request geometry and source");
}
struct JobWaitEvidence
{
    std::uint64_t elapsedMs = 0, longestPollMs = 0, polls = 0;
    RetainedOncePhase longestBefore = RetainedOncePhase::Inactive, longestAfter = RetainedOncePhase::Inactive;
};
JobWaitEvidence waitJob(OnceState& state, RetainedGrassOnceJob& job, RetainedOnceKey id, std::uint64_t& frame)
{
    // This bounded fixture call includes synchronous shader/PSO creation inside
    // Job.poll. The original production request deadline remains frame160.
    constexpr std::uint64_t waitBudgetMs = 45000;
    const auto start = GetTickCount64(); JobWaitEvidence evidence;
    for (;;)
    {
        const auto phaseBefore = job.stats().phase; const auto pollStart = GetTickCount64();
        const auto result = poll(state,job,id,frame++); const auto now = GetTickCount64();
        const auto pollMs = now-pollStart; ++evidence.polls; evidence.elapsedMs = now-start;
        if (pollMs >= evidence.longestPollMs)
        { evidence.longestPollMs = pollMs; evidence.longestBefore = phaseBefore; evidence.longestAfter = job.stats().phase; }
        if (evidence.elapsedMs >= waitBudgetMs || (result != NativeOnceResult::Submitted && frame >= 160) ||
            (result != NativeOnceResult::Pending && result != NativeOnceResult::Submitted))
            throw std::runtime_error(std::string("real finalized Once completion failure phase=")+retainedOncePhaseName(job.stats().phase)+" hr="+
                std::to_string(static_cast<std::int32_t>(job.stats().failure))+" frame="+std::to_string(frame)+" elapsed_ms="+
                std::to_string(evidence.elapsedMs)+" longest_poll_ms="+std::to_string(evidence.longestPollMs));
        if (result == NativeOnceResult::Submitted) break;
        Sleep(1);
    }
    need(job.stats().passed && job.stats().gbufferSubmitted && job.stats().gbufferVerified && job.stats().readbacksVerified,
        "actual Job success requires retired finite image inspection, not raster submission alone"); return evidence;
}
std::size_t control(OnceState& state, const SkyTextureSnapshot& texture, RetainedOnceKey id)
{
    auto renderer = std::make_unique<GrassRenderer>(); TerrainPipelineConfig config; config.layout = CloudTargetLayout::ViewerHDR;
    const auto source = scene(texture,id.requestId); const auto view = sceneView(); const auto mode = id.kind == NativeOnceKind::Simple ? TexturedMeshMode::OpaqueSimple : TexturedMeshMode::GrassMask;
    need(renderer->create(state.actual.fixture.device(),state.actual.fixture.direct(),config,source,nullptr,mode) == S_OK,
        "independent CPU-upload control uses exact production ViewerHDR target layout");
    state.actual.renderers.push_back(std::move(renderer)); state.actual.images.emplace_back(); const auto index = state.actual.renderers.size()-1;
    auto& out = *state.actual.renderers[index]; need(out.record(source,view) == S_OK,"record independent original-geometry CPU-upload control"); ++state.rasterRecords;
    for (unsigned plane = 0; plane < 4; ++plane)
    {
        auto* image = plane == 3 ? out.depthOutput() : out.output(plane);
        ok(state.actual.images[index][plane].create(state.actual.fixture.device(),image,view.width,view.height),"control readback allocation");
        ok(state.actual.images[index][plane].record(out.readbackCommands(),image),"control whole-plane readback recording");
    }
    state.actual.fixture.markExternalExecutionPossible(); need(out.submit() == S_OK && state.actual.fixture.drain() && out.ready() == S_OK,
        "actual control raster and all readbacks completed before oracle mapping"); return index;
}
void compare(OnceState& state, RetainedGrassOnceJob& job, std::size_t index)
{
    for (unsigned plane = 0; plane < 4; ++plane)
    {
        bool same = false; const auto* image = job.readback(plane);
        need(image && image->comparePixelBits(state.actual.images[index][plane],true,same) == S_OK && same,
            "actual Once finalized/COPY raster matches all pixel bits of independent CPU control for MRT and depth");
    }
    const auto& stats = job.stats(); need(stats.depthActivePixels > 0 && stats.depthActivePixels < 256 &&
        stats.rasterCoveragePixels == stats.normalMaterialAlphaPixels && stats.rasterCoveragePixels == stats.depthActivePixels &&
        stats.gbuffer[0].finite && stats.gbuffer[2].finite && stats.gbuffer[0].nonzeroPixels > 0 && stats.gbuffer[0].nonzeroPixels < 256,
        "Once image parity is nonvacuous with visible material and clear background");
}

std::string happy(OnceState& state, bool simple)
{
    const auto wrap = simple ? SkyTextureWrap::Mirror : SkyTextureWrap::Repeat;
    const auto filter = simple ? SkyTextureFilter::Linear : SkyTextureFilter::Point;
    const auto texture = publicTexture(state,wrap,filter); const auto id = key(simple ? 602 : 601,simple ? NativeOnceKind::Simple : NativeOnceKind::Grass);
    TerrainLightingParameters lighting; lighting.preExposure = 1.25f; lighting.ambient = {.1f,.2f,.3f};
    auto& job = accept(state,id,texture,true,simple ? &lighting : nullptr); auto* owner = job.finalizedTextures();
    std::uint64_t frame = 42; bool exclusive = true, sameFrame = true, publicN1 = false;
    if (!simple)
    {
        auto gate = geometryGate(state,job);
        need(poll(state,job,id,frame) == NativeOnceResult::Pending && !job.stats().gbufferSubmitted,"real geometry gate prevents raster during private texture preparation");
        const auto before = owner->telemetry();
        need(poll(state,job,id,frame) == NativeOnceResult::Pending,"same-frame Job remains pending behind actual geometry");
        const auto repeated = owner->telemetry();
        sameFrame = before.admissionPumps == repeated.admissionPumps && before.stream.finalizer.copy.copySubmissions == repeated.stream.finalizer.copy.copySubmissions &&
            before.stream.finalizer.postSubmissions == repeated.stream.finalizer.postSubmissions;
        need(sameFrame,"same-frame session polls never re-admit COPY or COMPUTE");
        const auto unrelated = ViewerTextureInbox::allocateResourceToken(); std::vector<std::uint8_t> bytes(16,255);
        auto prepared = state.actual.inbox.prepareRaw(unrelated,bytes.data(),bytes.size(),2,2,4);
        need(bool(prepared) && state.actual.inbox.publish(std::move(prepared)),"queue unrelated event in real public inbox");
        const auto queued = state.actual.inbox.telemetry().queued;
        need(poll(state,job,id,++frame) == NativeOnceResult::Pending,"private session can progress while public event remains queued");
        exclusive = queued == 1 && state.actual.inbox.telemetry().queued == queued;
        need(exclusive,"private finalized session never consumes the public producer inbox");
        (void)waitPublished(state.actual,unrelated);
        std::vector<std::uint8_t> nextPixels(texture.mips[0].bytes.data(),texture.mips[0].bytes.data()+16);
        for (auto& value : nextPixels) value = static_cast<std::uint8_t>(255-value);
        auto next = state.actual.inbox.prepareRaw(texture.resource,nextPixels.data(),nextPixels.size(),2,2,4);
        need(bool(next) && state.actual.inbox.publish(std::move(next)),"public producer replaces N with different N+1 while Once geometry remains held");
        const auto newer = waitPublished(state.actual,texture.resource,texture.revision);
        publicN1 = newer.revision > texture.revision;
        need(publicN1 && job.request()->source()->textures()[0].revision == texture.revision,
            "public cache really publishes N+1 while private Once keeps exact captured CPU N");
        ok(gate->Signal(1),"release actual geometry COPY gate"); ++frame;
    }
    const auto waited = waitJob(state,job,id,frame); ++state.rasterRecords;
    need(job.renderer() && job.renderer()->usesFinalizedTextures() && job.renderer()->usesCopyGeometry() &&
        job.stats().textureMipsRequested && job.stats().textureMipsPrepared,"same actual Once raster adopts finalized textures and DEFAULT COPY geometry");
    NativeCachedTextureLease lease;
    need(job.renderer()->finalizedTextureView(0,lease) == S_OK && lease.version == texture.revision && lease.srv.Format == DXGI_FORMAT_R32G32B32A32_FLOAT && lease.srv.Texture2D.MipLevels == 2 &&
        lease.sampler.MaxLOD == 0 && lease.sampler.Filter == skyTextureNativeFilter(filter) &&
        lease.sampler.AddressU == (simple ? D3D12_TEXTURE_ADDRESS_MODE_MIRROR : D3D12_TEXTURE_ADDRESS_MODE_WRAP),
        "actual captured Repeat/Point or Mirror/Linear sampler survives whole private mip session");
    const auto stats = owner->telemetry(); Com<ID3D12Fence> tail = owner->directFenceForTesting();
    need(stats.ready && stats.reservation == 1 && stats.tailIssued && stats.tailObserved && stats.submittedTails == 1 && stats.unusedTails == 0 &&
        stats.stream.finalizer.copy.copySubmissions == 1 && stats.stream.finalizer.baseDispatches == 1 && stats.stream.finalizer.mipDispatches == 1 &&
        waitFence(tail.Get(),1),"session's single actual DIRECT tail follows raster; one intentional extra COPY builds complete mip chain");
    const auto imageControl = control(state,cpuFloat(texture),id); compare(state,job,imageControl);
    if (simple)
    {
        need(job.stats().lightingRequested && job.stats().lightingSubmitted && job.stats().lightingVerified && job.lightingReadback(),"finalized Simple supports actual optional lighting and its own completion");
        CloudReadbackStats color;
        need(job.lightingReadback()->inspect(color) == S_OK && color.finite && color.pixels == 256 && color.nonzeroPixels > 0 &&
            job.stats().lightingOneAlphaPixels == job.stats().depthActivePixels,"actual lighting is finite and covers precisely retired raster depth");
    }
    const auto active = job.stats().depthActivePixels; closeJob(job);
    need(job.result() == NativeOnceResult::Submitted,"successful closed Job preserves verified completion for exact acknowledgement");
    std::ostringstream row; row << "{\"name\":\"" << (simple ? "simple_mirror_linear_lighting" : "grass_repeat_point_exclusive_frame_cap")
        << "\",\"completed\":true,\"planes\":4,\"pixels_per_plane\":256,\"all_pixel_bits_equal\":true,\"active_depth\":" << active
        << ",\"own_tail_value\":1,\"submitted_tails\":" << stats.submittedTails << ",\"unused_tails\":" << stats.unusedTails
        << ",\"private_copy_submissions\":" << stats.stream.finalizer.copy.copySubmissions << ",\"sampler_max_lod\":0,\"generated_srv_levels\":2,\"public_inbox_exclusive\":" << (exclusive ? "true" : "false")
        << ",\"wait_budget_ms\":45000,\"wait_elapsed_ms\":" << waited.elapsedMs << ",\"longest_poll_ms\":" << waited.longestPollMs << ",\"poll_count\":" << waited.polls
        << ",\"longest_poll_before_phase\":" << quote(retainedOncePhaseName(waited.longestBefore)) << ",\"longest_poll_after_phase\":" << quote(retainedOncePhaseName(waited.longestAfter))
        << ",\"same_frame_admission_cap\":" << (sameFrame ? "true" : "false") << ",\"public_n1_replaced_source\":" << (publicN1 ? "true" : "false") << ",\"frozen_original_revision\":true,\"lighting_verified\":" << (simple ? "true" : "false") << '}'; return row.str();
}
std::string legacyFalse(OnceState& state)
{
    const auto texture = publicTexture(state); const auto id = key(603,NativeOnceKind::Simple); auto& job = accept(state,id,texture,false);
    need(!job.finalizedTextures() && job.request()->texturesForAdoption()->created(),"default false mode retains existing early COPY texture binding path");
    std::uint64_t frame = 42; const auto waited = waitJob(state,job,id,frame); ++state.rasterRecords;
    need(job.renderer() && !job.renderer()->usesFinalizedTextures() && job.renderer()->copyCache() == &state.actual.cache &&
        !job.stats().textureMipsRequested && !job.stats().textureMipsPrepared,"legacy Once default does not silently opt into finalized path");
    const auto imageControl = control(state,texture,id); compare(state,job,imageControl); closeJob(job);
    std::ostringstream row; row << "{\"name\":\"legacy_generate_false\",\"completed\":true,\"all_pixel_bits_equal\":true,\"planes\":4,\"pixels_per_plane\":256,\"original_rgba8_cpu_control\":true,\"finalized_owner_absent\":true,\"wait_budget_ms\":45000,\"wait_elapsed_ms\":" << waited.elapsedMs
        << ",\"longest_poll_ms\":" << waited.longestPollMs << ",\"poll_count\":" << waited.polls << ",\"longest_poll_before_phase\":" << quote(retainedOncePhaseName(waited.longestBefore))
        << ",\"longest_poll_after_phase\":" << quote(retainedOncePhaseName(waited.longestAfter)) << '}'; return row.str();
}
std::string beforeRasterCancel(OnceState& state)
{
    const auto texture = publicTexture(state);
    RetainedGrassOnceJob oldEpoch; const auto oldSource = scene(texture,600,17); const auto oldView = sceneView();
    need(oldEpoch.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,
        key(600),40,41,160,2,oldSource,oldView,nullptr,nullptr,true,nullptr) == E_INVALIDARG && !oldEpoch.created(),
        "finalized Once rejects historical test-only source epoch17 instead of backend epoch73 before ownership");
    auto& immediate = accept(state,key(604),texture); Com<ID3D12Fence> unusedTail = immediate.finalizedTextures()->directFenceForTesting();
    need(immediate.finalizedTextures()->telemetry().stream.finalizer.copy.copySubmissions == 0,"immediate cancellation begins before private COPY admission");
    closeJob(immediate); need(waitFence(unusedTail.Get(),1) && !immediate.stats().gbufferSubmitted,"unused pre-record reservation was fulfilled by actual owned queue tail");
    const auto id = key(605); auto& pending = accept(state,id,texture); auto geometry = geometryGate(state,pending); auto post = postGate(state,pending);
    std::uint64_t frame = 42; const auto start = GetTickCount64();
    while (!pending.finalizedTextures()->telemetry().stream.finalizer.postSubmissions)
    {
        if (poll(state,pending,id,frame++) != NativeOnceResult::Pending || frame >= 160 || GetTickCount64()-start >= 5000) throw std::runtime_error("held private post submission timeout"); Sleep(1);
    }
    const auto before = pending.finalizedTextures()->telemetry();
    for (unsigned retry = 0; retry < 3; ++retry) need(pending.closeNonBlocking() == S_FALSE,"cancel close cannot free executing post or geometry behind actual gates");
    auto* owner = pending.finalizedTextures(); const auto held = owner->telemetry(); Com<ID3D12Fence> tail = owner->directFenceForTesting();
    need(!pending.stats().gbufferSubmitted && held.tailIssued && held.unusedTails == 1 && held.submittedTails == 0 &&
        held.stream.finalizer.outputBytes == before.stream.finalizer.outputBytes && held.stream.finalizer.outputBytes > 0 && waitFence(tail.Get(),1),
        "unused DIRECT point completion cannot reclaim blocked private COMPUTE output");
    ok(post->Signal(1),"release cancelled private post test gate"); ok(geometry->Signal(1),"release cancelled geometry COPY gate"); closeJob(pending);
    return "{\"name\":\"cancel_before_raster_pending_post\",\"completed\":true,\"old_source_epoch_rejected\":true,\"immediate_unused_tail_completed\":1,\"raster_submitted\":false,\"unused_tails\":1,\"blocked_close_i32\":[1,1,1],\"post_allocation_retained\":true}";
}
std::string afterRasterClose(OnceState& state)
{
    const auto texture = publicTexture(state); const auto id = key(606); auto& job = accept(state,id,texture);
    state.actual.fixture.blockConsumer(2); std::uint64_t frame = 42; const auto start = GetTickCount64();
    while (!job.stats().gbufferSubmitted)
    {
        if (poll(state,job,id,frame++) != NativeOnceResult::Pending || frame >= 160 || GetTickCount64()-start >= 5000) throw std::runtime_error("held actual Once raster submission timeout"); Sleep(1);
    }
    ++state.rasterRecords; auto* owner = job.finalizedTextures(); const auto before = owner->telemetry(); Com<ID3D12Fence> tail = owner->directFenceForTesting();
    need(before.tailIssued && !before.tailObserved && before.submittedTails == 1 && before.unusedTails == 0 && tail->GetCompletedValue() == 0 &&
        !job.stats().readbacksVerified,"real raster Execute is pending; its owned DIRECT tail cannot complete through test gate");
    auto* renderer = job.renderer(); auto* request = job.request();
    for (unsigned retry = 0; retry < 3; ++retry) need(job.closeNonBlocking() == S_FALSE,"actual raster and owned tail retain whole Job during repeated close");
    need(job.renderer() == renderer && job.request() == request && job.finalizedTextures() == owner &&
        owner->telemetry().stream.finalizer.outputBytes == before.stream.finalizer.outputBytes,"pending close preserves renderer, request, texture session and physical output charge");
    state.actual.fixture.releaseConsumer(); need(state.actual.fixture.drain() && waitFence(tail.Get(),1),"actual raster and owned DIRECT tail retire after independent gate release");
    closeJob(job); need(job.result() == NativeOnceResult::Failed && !job.stats().readbacksVerified,"cancelled submitted Job does not manufacture verified-success acknowledgement");
    return "{\"name\":\"post_raster_owned_tail_close\",\"completed\":true,\"submitted_tails\":1,\"unused_tails\":0,\"tail_before_release\":0,\"tail_after_release\":1,\"blocked_close_i32\":[1,1,1],\"all_owners_retained\":true,\"no_fake_verified_success\":true}";
}
std::string freshnessStops(OnceState& state)
{
    for (unsigned reason = 0; reason < 3; ++reason)
    {
        const auto texture = publicTexture(state); const auto id = key(610+reason); auto& job = accept(state,id,texture); auto gate = geometryGate(state,job);
        need(poll(state,job,id,42) == NativeOnceResult::Pending && !job.stats().gbufferSubmitted,"freshness guard case owns genuinely pending geometry");
        if (reason == 0)
        {
            state.actual.inbox.remove(texture.resource);
            need(state.actual.inbox.telemetry().queued == 1 && state.actual.inbox.pendingStatus(texture.resource,epoch) == TextureCopyMiss::Removed,
                "Remove is genuinely queued before sole public COPY dispatcher consumes it");
            need(state.actual.cache.pump(1,8192) == S_FALSE && state.actual.inbox.telemetry().queued == 0 &&
                state.actual.inbox.pendingStatus(texture.resource,epoch) != TextureCopyMiss::Removed &&
                !state.actual.cache.retainedResourceValid(texture.resource,epoch),
                "event-only S_FALSE consumes Remove and preserves durable cache invalidity after inbox tombstone is popped");
        }
        if (reason == 1)
        {
            state.actual.inbox.configure(false,epoch); state.actual.inbox.configure(true,epoch); SkyTextureSnapshot revoked;
            need(state.actual.cache.lookup(texture.resource,epoch,revoked).reason == TextureCopyMiss::StaleEpoch,
                "unconsumed generation reset initially makes public cache lookup stale");
            need(state.actual.cache.pump(1,8192) == S_FALSE && state.actual.inbox.telemetry().queued == 0 &&
                state.actual.cache.lookup(texture.resource,epoch,revoked).reason != TextureCopyMiss::StaleEpoch && !revoked.resource &&
                !state.actual.cache.retainedResourceValid(texture.resource,epoch),
                "nonzero event budget consumes Reset with S_FALSE while old publication remains revoked");
        }
        need(poll(state,job,id,reason == 2 ? 160 : 43) == NativeOnceResult::Failed && !job.stats().gbufferSubmitted,
            "durable Remove, generation Reset or fixed deadline stops before actual raster Execute");
        const auto wanted = reason == 0 ? RetainedOnceFailure::Removed : reason == 1 ? RetainedOnceFailure::Reset : RetainedOnceFailure::Expired;
        need(job.request()->failureReason() == wanted && job.stats().failureRecorded,"first explicit Once freshness failure remains diagnostic and typed");
        ok(gate->Signal(1),"release failed request geometry owner"); closeJob(job);
        need(state.actual.cache.pump(0,0) == S_OK,"observe completed public COPY owners after stopped Once");
    }
    return "{\"name\":\"remove_reset_deadline_before_raster\",\"completed\":true,\"durable_remove_after_public_dispatch\":true,\"same_epoch_reset\":true,\"fixed_deadline\":true,\"raster_submitted\":false}";
}
void diagnostics(ID3D12InfoQueue* info, std::ostringstream& data)
{
    unsigned errors = 0, corruptions = 0, warnings = 0, unexpected = 0; const auto count = info->GetNumStoredMessages(), discarded = info->GetNumMessagesDiscardedByMessageCountLimit();
    need(count <= 8192 && discarded == 0,"bounded full diagnostics retained after all real owners closed");
    data << ",\"debug\":{\"discarded\":" << discarded << ",\"messages\":[";
    for (UINT64 index = 0; index < count; ++index)
    {
        SIZE_T size = 0; if (FAILED(info->GetMessage(index,nullptr,&size)) || size < sizeof(D3D12_MESSAGE) || size > 65536) throw std::runtime_error("invalid diagnostic size");
        std::vector<std::uint8_t> bytes(size); auto* message = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        if (FAILED(info->GetMessage(index,message,&size))) throw std::runtime_error("diagnostic read failed");
        if (index) data << ',';
        data << "{\"id\":" << static_cast<unsigned>(message->ID) << ",\"severity\":" << static_cast<unsigned>(message->Severity) << ",\"category\":" << static_cast<unsigned>(message->Category)
            << ",\"description\":" << quote(message->pDescription ? message->pDescription : "") << '}';
        errors += message->Severity == D3D12_MESSAGE_SEVERITY_ERROR; corruptions += message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION;
        if (message->Severity == D3D12_MESSAGE_SEVERITY_WARNING) { ++warnings; unexpected += message->ID != D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE || message->Category != D3D12_MESSAGE_CATEGORY_EXECUTION; }
    }
    data << "],\"errors\":" << errors << ",\"corruptions\":" << corruptions << ",\"warnings\":" << warnings << ",\"unexpected_warnings\":" << unexpected << ",\"expected_id820_warnings\":" << expectedClearWarnings << '}';
    need(!errors && !corruptions && !unexpected && warnings == expectedClearWarnings,"only exact predeclared raster clear warnings820 accepted; no other warnings or errors");
}
}
int main(int argc, char** argv)
{
    std::filesystem::path output; bool gbv = false;
    for (int n = 1; n < argc; ++n) { const std::string arg = argv[n]; if (arg == "--output" && n+1 < argc) output = std::filesystem::u8path(argv[++n]); else if (arg == "--gpu-validation") gbv = true; else return 2; }
    if (output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string adapter, failure, status = "FAIL"; int code = 1; std::ostringstream data;
    try
    {
        OnceOwner owner; auto& state = owner.get();
        if (!state.actual.fixture.initialize(gbv,adapter)) { status = "NOT_RUN"; code = 77; failure = "Hardware/debug/validation unavailable"; }
        else
        {
            bool diagnosticAttempted = false;
            try
            {
                createPublicCache(state);
                const std::array<std::string,6> families{{happy(state,false),happy(state,true),legacyFalse(state),beforeRasterCancel(state),afterRasterClose(state),freshnessStops(state)}};
                data << ",\"families\":["; for (unsigned n = 0; n < families.size(); ++n) { if (n) data << ','; data << families[n]; } data << ']';
                need(state.rasterRecords == expectedRasterRecords && state.close(),"planned real raster inventory and all CPU/GPU owners closed");
                data << ",\"raster_recordings\":" << state.rasterRecords << ",\"cleanup_complete\":true";
                diagnosticAttempted = true; diagnostics(state.actual.fixture.info(),data); status = "PASS"; code = 0;
            }
            catch (...)
            {
                const bool terminalBefore = state.terminal(); const bool cleaned = state.close(); const bool terminal = terminalBefore || state.terminal();
                data << ",\"failure_cleanup_complete\":" << (cleaned ? "true" : "false");
                if (terminal) data << ",\"terminal_failure_diagnostics_skipped\":true";
                else if (!diagnosticAttempted) { try { diagnostics(state.actual.fixture.info(),data); } catch (...) {} }
                if (!cleaned) owner.quarantine(); throw;
            }
        }
    }
    catch (const std::exception& error) { failure = error.what(); }
    const auto report = "{\"schema\":\"firedodo-native-finalized-once-gpu-v1\",\"status\":"+quote(status)+",\"adapter\":"+quote(adapter)+",\"checks\":"+std::to_string(checks)+
        ",\"gpu_validation\":"+(gbv ? "true" : "false")+",\"failure\":"+quote(failure)+",\"process_id\":"+std::to_string(GetCurrentProcessId())+
        ",\"viewer_contact\":false,\"normal_viewer_activation\":false,\"public_inbox_consumer\":\"legacy_COPY_cache_only\",\"intentional_private_extra_copy\":true,\"direct_domain\":\"per_Once_session_owned_actual_tail\",\"parity_scope\":\"endpoint_same_format_RGBA32F_controls_and_original_RGBA8_legacy\""+data.str()+"}\n";
    try { writeNew(output,report); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } std::cout << report; return code;
}
