// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Existing bridge combination: shared geometry + published COPY/mip memo.
// Only this entry runs; inherited component entry remains a reference.
#define FIREDODO_GEOMETRY_CACHE_TEST_HOOKS
#define FIREDODO_PUBLISHED_COPY_ONCE_ENTRY firedodo_combined_reference_entry
#include "firedodo_native_published_copy_once_test.cpp"
#undef FIREDODO_PUBLISHED_COPY_ONCE_ENTRY
#include "../firedodo_gpu_budget_pressure.h"

namespace
{
constexpr unsigned combinedRasters = 8, combinedWarnings = 24;
struct CombinedState
{
    GrassGeometryCache geometry;
    OnceState once;
    SkyTextureSnapshot original, next;
    GrassFrameView moved;
    NativeGeometryCopyView originalGeometry{};
    NativeFinalizedTexture nextPublication;
    RetainedGrassOnceJob* pending = nullptr;
    Com<ID3D12Fence> geometryGate, downstreamTail;
    std::size_t initialControl = 0, movedControl = 0, textureControl = 0;
    unsigned acceptedJobs = 0, verifiedJobs = 0, rawCancelledPairs = 0;
    bool geometryCreated = false, prematureParentClose = false;
    bool terminal() const noexcept
    { return prematureParentClose || FAILED(geometry.failureReason()) || once.terminal(); }
    bool close() noexcept
    {
        if (terminal()) return false;
        for (const auto& gate : once.geometryGates) if (FAILED(gate->Signal(1))) return false;
        for (const auto& gate : once.postGates) if (FAILED(gate->Signal(1))) return false;
        if (!once.actual.fixture.releaseGateNoThrow() || !once.actual.fixture.drain()) return false;
        for (const auto& renderer : once.actual.renderers) if (renderer && renderer->ready() != S_OK) return false;
        once.actual.renderers.clear(); nextPublication.reset();
        const auto start = GetTickCount64();
        for (const auto& job : once.jobs) for (;;)
        {
            const auto hr = job->closeNonBlocking(); if (hr == S_OK) break;
            if (FAILED(hr) || GetTickCount64()-start >= 5000) return false; Sleep(1);
        }
        if (terminal()) return false;
        for (;;)
        {
            const auto hr = geometry.closeNonBlocking(); if (hr == S_OK) { geometryCreated = false; break; }
            if (FAILED(hr) || GetTickCount64()-start >= 5000) return false; Sleep(1);
        }
        // The inherited owner closes its texture parent only AFTER all shared
        // geometry borrowers and the geometry service have explicitly retired.
        return !terminal() && once.close();
    }
};
class CombinedOwner
{
    std::unique_ptr<CombinedState> m = std::make_unique<CombinedState>();
public:
    CombinedState& get() { return *m; }
    void quarantine() noexcept { (void)m.release(); }
    ~CombinedOwner() { if (m && !m->close()) (void)m.release(); }
};
GrassSnapshot combinedScene(const SkyTextureSnapshot& texture, std::uint64_t frame, std::uint64_t revision, bool changed = false)
{
    std::array<GrassVertex,4> vertices{}; const float span = 9.f/8.f, x = changed ? .5f : .75f;
    vertices[0].position = {-x,-.75f,.5f}; vertices[0].uv = {0,span};
    vertices[1].position = {-x,.75f,.5f}; vertices[1].uv = {0,0};
    vertices[2].position = {x,-.75f,.5f}; vertices[2].uv = {span,span};
    vertices[3].position = {x,.75f,.5f}; vertices[3].uv = {span,0};
    for (auto& vertex : vertices) { vertex.normal = {0,0,1}; vertex.color = {128,255,64,255}; }
    const std::array<std::uint32_t,6> indices{0,2,1,2,3,1}; GrassDrawSource draw;
    draw.resource = 1001; draw.revision = revision; draw.vertices = vertices.data(); draw.vertexCount = vertices.size();
    draw.indices = indices.data(); draw.indexCount = indices.size(); draw.texture = &texture;
    GrassSnapshot out; need(out.capture({frame,epoch,ownerId,revision},&draw,1) == GrassCheck::Ready,
        "composite source freezes real backend epoch and new frame while geometry authority remains exact packed bytes"); return out;
}
RetainedGrassOnceJob& combinedAccept(CombinedState& state, const GrassSnapshot& source, const GrassFrameView& view, RetainedOnceKey id)
{
    auto owned = std::make_unique<RetainedGrassOnceJob>(); auto& job = *owned; state.once.jobs.push_back(std::move(owned));
    auto config = configuration(NativeFinalizedSamplingPolicy::GeneratedTrilinear); config.reuseCompletedOutputs = true;
    need(job.accept(state.once.actual.fixture.device(),state.once.actual.fixture.direct(),state.once.actual.cache,state.once.actual.inbox,
        id,source.identity().frame,source.identity().frame+1,160,1,source,view,nullptr,&state.geometry,true,&config) == S_OK &&
        job.request() && job.request()->geometry()->usesCache() && job.finalizedTextures(),
        "actual Once adopts BOTH persistent geometry service and PublishedCopy finalized-texture path");
    ++state.acceptedJobs; config.reuseCompletedOutputs = false;
    need(job.stats().textureMemoRequested && job.finalizedTextures()->telemetry().reuseCompletedOutputs,
        "each actual Job latches memo policy rather than borrowing caller config"); return job;
}
void completed(CombinedState& state, RetainedGrassOnceJob& job, RetainedOnceKey id, std::uint64_t frame)
{
    waitJob(state.once,job,id,frame);
    need(job.renderer()->usesCopyGeometry() && job.renderer()->usesFinalizedTextures() && job.request()->geometry()->usesCache(),
        "verified real renderer consumes DEFAULT geometry and finalized mip SRV together"); ++state.verifiedJobs;
}
std::size_t combinedControl(CombinedState& state, const GrassSnapshot& source, const GrassFrameView& view)
{
    auto renderer = std::make_unique<GrassRenderer>(); TerrainPipelineConfig config; config.layout = CloudTargetLayout::ViewerHDR;
    need(renderer->create(state.once.actual.fixture.device(),state.once.actual.fixture.direct(),config,source,nullptr,TexturedMeshMode::OpaqueSimple) == S_OK &&
        !renderer->usesCopyGeometry() && !renderer->usesFinalizedTextures(),"independent control really uses CPU-upload geometry and independently generated float mip chain");
    state.once.actual.renderers.push_back(std::move(renderer)); state.once.actual.images.emplace_back(); const auto index = state.once.actual.renderers.size()-1;
    auto& out = *state.once.actual.renderers[index]; need(out.record(source,view) == S_OK,"record independent combined-state reference"); ++state.once.rasterRecords;
    for (unsigned plane = 0; plane < 4; ++plane)
    {
        auto* image = plane == 3 ? out.depthOutput() : out.output(plane);
        ok(state.once.actual.images[index][plane].create(state.once.actual.fixture.device(),image,view.width,view.height),"whole-plane composite reference readback");
        ok(state.once.actual.images[index][plane].record(out.readbackCommands(),image),"record independent composite reference copy");
    }
    state.once.actual.fixture.markExternalExecutionPossible(); need(out.submit() == S_OK && state.once.actual.fixture.drain() && out.ready() == S_OK,
        "CPU-reference raster and all four copies really retire before comparison"); return index;
}
void combinedCompare(CombinedState& state, RetainedGrassOnceJob& job, std::size_t reference, bool internallyVerified)
{
    for (unsigned plane = 0; plane < 4; ++plane)
    {
        bool same = false; const auto* image = job.readback(plane);
        need(image && image->comparePixelBits(state.once.actual.images[reference][plane],true,same) == S_OK && same,
            "EVERY pixel bit across three MRTs and D32 equals independent CPU geometry/float-chain reference");
    }
    CloudReadbackStats depthStats{}, colorStats{}; CloudReadbackDepthStats depth{};
    need(job.readback(3)->inspect(depthStats,nullptr,&depth) == S_OK && depthStats.finite && depthStats.pixels == 256 && depth.activePixels > 0 && depth.activePixels < 256 &&
        job.readback(0)->inspect(colorStats) == S_OK && colorStats.finite && colorStats.nonzeroPixels > 0,
        "actual composite image has finite visible depth/color plus nonempty clear background");
    need(job.stats().readbacksVerified == internallyVerified,"raw readback equality never fabricates internal Job verification");
    if (!internallyVerified) ++state.rawCancelledPairs;
}
void differentControls(CombinedState& state, std::size_t a, std::size_t b)
{
    bool same = true;
    need(state.once.actual.images[a][0].comparePixelBits(state.once.actual.images[b][0],true,same) == S_OK && !same,
        "deliberate matrix texture or vertex mutation changes the independently rendered image");
}
bool sameGeometry(const NativeGeometryCopyView& a, const NativeGeometryCopyView& b)
{
    return a.vertexBuffer == b.vertexBuffer && a.indexBuffer == b.indexBuffer && a.ticket.owner == b.ticket.owner && a.ticket.deviceEpoch == b.ticket.deviceEpoch &&
        a.ticket.serial == b.ticket.serial && a.ticket.resource == b.ticket.resource && a.ticket.revision == b.ticket.revision &&
        a.vertexView.BufferLocation == b.vertexView.BufferLocation && a.vertexView.SizeInBytes == b.vertexView.SizeInBytes && a.vertexView.StrideInBytes == b.vertexView.StrideInBytes &&
        a.indexView.BufferLocation == b.indexView.BufferLocation && a.indexView.SizeInBytes == b.indexView.SizeInBytes && a.indexView.Format == b.indexView.Format;
}
void retainOutput(RetainedGrassOnceJob& job, const SkyTextureSnapshot& source, NativeFinalizedTexture& out)
{ need(job.finalizedTextures()->retainCompletedOutput(source.resource,source.revision,out) == S_OK && out.valid(),"observe actual prepared opaque output without inventing GPU permission"); }
std::string coldAndHot(CombinedState& state)
{
    state.original = publicTexture(state.once); const auto view = camera(); const auto idA = key(1201); const auto sourceA = combinedScene(state.original,40,1201);
    auto& a = combinedAccept(state,sourceA,view,idA); need(!a.finalizedTextures()->telemetry().memoHit,"cold combined Job misses unpopulated mip memo"); completed(state,a,idA,42);
    NativeFinalizedTexture outputA; retainOutput(a,state.original,outputA); Com<ID3D12Fence> tailA = a.finalizedTextures()->directFenceForTesting();
    need(a.renderer()->geometryView(state.originalGeometry) == S_OK && a.request()->geometry()->logicalRevision() == 1 && state.geometry.telemetry().cache.copy.copySubmissions == 1,
        "first combined Job creates one real immutable geometry COPY version");
    state.initialControl = combinedControl(state,combinedScene(cpuReference(state.original),40,1201),view); combinedCompare(state,a,state.initialControl,true); closeJob(a);
    const auto before = state.once.producer->telemetry(); state.moved = view; state.moved.matrices[0].modelViewProjection[12] = .125f;
    const auto idB = key(1202); const auto sourceB = combinedScene(state.original,41,1202); auto& b = combinedAccept(state,sourceB,state.moved,idB);
    need(b.finalizedTextures()->telemetry().memoHit && b.request()->source()->identity().frame != sourceA.identity().frame,"new captured frame/matrix imports warm mip publication");
    Com<ID3D12Fence> tailB = b.finalizedTextures()->directFenceForTesting();
    need(tailA.Get() != tailB.Get() && tailA->GetCompletedValue() == 1 && tailB->GetCompletedValue() == 0,"different actual Job DIRECT fences each own their own numeric reservation1"); completed(state,b,idB,43);
    NativeGeometryCopyView actual; NativeFinalizedTexture outputB; retainOutput(b,state.original,outputB);
    need(b.renderer()->geometryView(actual) == S_OK && sameGeometry(state.originalGeometry,actual) && b.request()->geometry()->logicalRevision() == 1 &&
        state.geometry.telemetry().cache.copy.copySubmissions == 1 && state.geometry.telemetry().reusedPackets == 1 && outputA.samePublication(outputB),
        "matrix/frame-only Job reuses exact typed geometry VB/IB and identical opaque mip publication");
    const auto after = state.once.producer->telemetry();
    need(after.sourceCopy.copySubmissions == before.sourceCopy.copySubmissions && after.copy.copySubmissions == 0 && after.postSubmissions == before.postSubmissions &&
        after.baseDispatches == before.baseDispatches && after.mipDispatches == before.mipDispatches && tailB->GetCompletedValue() == 1,
        "hot combined Job adds no geometry/source COPY or mip COMPUTE dispatch");
    state.movedControl = combinedControl(state,combinedScene(cpuReference(state.original),41,1202),state.moved); combinedCompare(state,b,state.movedControl,true); differentControls(state,state.initialControl,state.movedControl);
    outputA.reset(); outputB.reset(); closeJob(b);
    return "{\"name\":\"cold_hot_geometry_and_mip_reuse\",\"completed\":true,\"rasters\":4,\"verified_jobs\":2,\"pixel_pairs\":2048,\"same_geometry_ticket_vb_ib\":true,\"geometry_copies_before\":1,\"geometry_copies_after\":1,\"same_mip_publication\":true,\"extra_texture_copy_or_post\":0,\"new_frame_and_matrix\":true,\"matrix_image_changes\":true,\"distinct_actual_job_fences\":true,\"each_job_tail\":1}";
}
std::string textureOnly(CombinedState& state)
{
    const auto before = state.once.producer->telemetry(); const auto geometryCopies = state.geometry.telemetry().cache.copy.copySubmissions;
    state.next = publicTexture(state.once,state.original.resource,true); need(state.next.revision > state.original.revision,"publish genuine texture-onlyN+1");
    const auto id = key(1203); const auto source = combinedScene(state.next,42,1203); auto& job = combinedAccept(state,source,state.moved,id);
    need(!job.finalizedTextures()->telemetry().memoHit,"texture-only publication invalidates old complete mip packet"); completed(state,job,id,44);
    NativeGeometryCopyView geometry; retainOutput(job,state.next,state.nextPublication);
    need(job.renderer()->geometryView(geometry) == S_OK && sameGeometry(state.originalGeometry,geometry) && job.request()->geometry()->logicalRevision() == 1 &&
        state.geometry.telemetry().cache.copy.copySubmissions == geometryCopies,"new texture revision does not invalidate unchanged packed geometry");
    const auto after = state.once.producer->telemetry();
    need(after.sourceCopy.copySubmissions == before.sourceCopy.copySubmissions+1 && after.copy.copySubmissions == 0 && after.postSubmissions == before.postSubmissions+1 &&
        after.baseDispatches == before.baseDispatches+1 && after.mipDispatches == before.mipDispatches+5,"only actual source texture COPY and one complete mip conversion are new");
    state.textureControl = combinedControl(state,combinedScene(cpuReference(state.next),42,1203),state.moved); combinedCompare(state,job,state.textureControl,true); differentControls(state,state.movedControl,state.textureControl); closeJob(job);
    return "{\"name\":\"texture_only_update_preserves_geometry\",\"completed\":true,\"rasters\":2,\"verified_jobs\":1,\"pixel_pairs\":1024,\"same_geometry_ticket_vb_ib\":true,\"extra_geometry_copies\":0,\"public_texture_copies\":1,\"base_dispatches\":1,\"mip_dispatches\":5,\"texture_image_changes\":true}";
}
std::string vertexPrepare(CombinedState& state)
{
    const auto before = state.once.producer->telemetry();
    ok(state.once.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.geometryGate)),"fresh separate geometry COPY gate"); state.once.geometryGates.push_back(state.geometryGate);
    auto* queue = state.geometry.copyQueueForTesting(); need(queue && queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_COPY,"borrow actual shared geometry COPY queue for test gate only");
    ok(queue->Wait(state.geometryGate.Get(),1),"queue geometry gate BEFORE new revision admission or submission");
    const auto id = key(1204); const auto source = combinedScene(state.next,43,1204,true); state.pending = &combinedAccept(state,source,state.moved,id); auto& job = *state.pending;
    need(job.request()->geometry()->logicalRevision() == 2 && job.finalizedTextures()->telemetry().memoHit,"same-count vertex change advances only geometry revision while mip memo hits");
    std::uint64_t frame = 45; const auto start = GetTickCount64();
    while (!job.finalizedTextures()->telemetry().ready)
    { need(poll(state.once,job,id,frame++) == NativeOnceResult::Pending,"blocked geometry permits actual warm mip preparation only"); if (frame >= 160 || GetTickCount64()-start >= 5000) throw std::runtime_error("combined prepared texture timeout"); Sleep(1); }
    NativeGeometryCopyView absent; NativeFinalizedTexture actual; retainOutput(job,state.next,actual);
    need(job.request()->geometry()->view(source,absent) == E_PENDING && !absent.vertexBuffer && !job.stats().gbufferSubmitted && !job.renderer() &&
        state.geometry.telemetry().cache.copy.copySubmissions == 2 && state.geometry.telemetry().cache.copy.inFlightCopies == 1 && state.nextPublication.samePublication(actual),
        "exactG2 never falls back to publishedG1 and actual prepared mip output is exactly the retained C publication");
    const auto after = state.once.producer->telemetry();
    need(after.sourceCopy.copySubmissions == before.sourceCopy.copySubmissions && after.copy.copySubmissions == 0 && after.postSubmissions == before.postSubmissions &&
        after.baseDispatches == before.baseDispatches && after.mipDispatches == before.mipDispatches,"vertex-only update causes no repeated texture COPY or mip dispatch");
    actual.reset(); state.nextPublication.reset();
    return "{\"name\":\"vertex_only_exact_pending_geometry\",\"completed\":true,\"rasters\":0,\"pixel_pairs\":0,\"geometry_revision\":2,\"extra_geometry_copies\":1,\"real_copy_gate_before_admission\":true,\"no_old_geometry_fallback\":true,\"prepared_same_mip_publication\":true,\"extra_texture_copy_or_post\":0,\"debug_token_copies_released\":true}";
}
void injectedCombinedPressure(CombinedState& state)
{
    const auto luid = state.once.actual.fixture.device()->GetAdapterLuid(); firedodo_gpu::BudgetSnapshot sample;
    sample.attempted = sample.scopeValid = sample.luidKnown = true; sample.backendEpoch = epoch; sample.serial = 100; sample.nodeIndex = 0;
    sample.luidLow = luid.LowPart; sample.luidHigh = luid.HighPart; sample.ageSeconds = 0; sample.result = S_OK; sample.stage = "INJECTED_POLICY_SAMPLE";
    sample.local.known = true; sample.local.result = S_OK; sample.local.budgetBytes = 1024ull*1024*1024; sample.local.usageBytes = sample.local.budgetBytes+1024*1024;
    need(state.once.actual.cache.observeDerivedMemoBudget(sample) == S_OK && state.once.actual.cache.telemetry().memoTrimPending,"scoped injected policy pressure requests memo trim before parent closure");
}
std::string bothParentsPending(CombinedState& state)
{
    need(state.pending && state.pending->created(),"last family resumes the exact retained prepared D Job"); auto& job = *state.pending; const auto id = key(1204);
    state.once.actual.fixture.blockConsumer(2); ok(state.geometryGate->Signal(1),"release only test geometry COPY gate");
    std::uint64_t frame = 55; const auto start = GetTickCount64();
    while (!job.stats().gbufferSubmitted)
    { need(poll(state.once,job,id,frame++) == NativeOnceResult::Pending,"combined D progresses to actual DIRECT raster behind fresh gate"); if (frame >= 160 || GetTickCount64()-start >= 45000) throw std::runtime_error("combined raster submit timeout"); Sleep(1); }
    ++state.once.rasterRecords; auto* request = job.request(); auto* renderer = job.renderer(); auto* textures = job.finalizedTextures(); Com<ID3D12Fence> ownedTail = textures->directFenceForTesting();
    ok(state.once.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.downstreamTail)),"independent downstream test DIRECT proof fence");
    ok(state.once.actual.fixture.direct()->Signal(state.downstreamTail.Get(),1),"queue only test-owned downstream tail after real raster and geometry/texture seals");
    need(ownedTail->GetCompletedValue() == 0 && state.downstreamTail->GetCompletedValue() == 0 && textures->telemetry().submittedTails == 1 && !job.stats().readbacksVerified,
        "actual same-queue DIRECT use and owned Job tail remain genuinely pending, without comparing foreign fence scalars");
    const auto geometryBytes = state.geometry.telemetry().cache.copy.residentDestinationBytes; const auto outputBytes = state.once.producer->telemetry().outputBytes;
    need(geometryBytes > 0 && outputBytes > 0,"both physical parent allocations exist before pending trim/close"); injectedCombinedPressure(state);
    for (unsigned n = 0; n < 3; ++n) need(state.once.actual.cache.trimDerivedMemoNonBlocking() == S_FALSE,"active combined derived consumer defers pressure trim");
    for (unsigned n = 0; n < 3; ++n)
    {
        const auto geo = state.geometry.closeNonBlocking(); if (geo == S_OK) { state.geometryCreated = false; state.prematureParentClose = true; }
        need(geo == S_FALSE,"geometry parent retains active packet and renderer binding");
        const auto texture = state.once.actual.cache.closeNonBlocking();
        if (texture == S_OK) { state.once.producer = nullptr; state.once.actual.cacheCreated = false; state.prematureParentClose = true; }
        need(texture == S_FALSE,"texture parent retains shared producer and private actual DIRECT user");
        need(job.closeNonBlocking() == S_FALSE,"Job cancellation cannot release either physical parent before actual DIRECT completion");
    }
    need(job.request() == request && job.renderer() == renderer && job.finalizedTextures() == textures &&
        state.geometry.telemetry().cache.copy.residentDestinationBytes == geometryBytes && state.once.producer->telemetry().outputBytes == outputBytes &&
        state.once.producer->telemetry().borrowedSession && state.geometry.telemetry().bindingBorrows > 0 && !job.stats().readbacksVerified,
        "both wrappers request renderer bindings and allocation charges survive repeated logical closure");
    state.once.actual.fixture.releaseConsumer(); need(state.once.actual.fixture.drain() && waitFence(ownedTail.Get(),1) && waitFence(state.downstreamTail.Get(),1) && renderer->ready() == S_OK,
        "actual downstream completion proves all recorded commands and seals retired before raw readback mapping");
    const auto reference = combinedControl(state,combinedScene(cpuReference(state.next),43,1204,true),state.moved); combinedCompare(state,job,reference,false); differentControls(state,state.textureControl,reference);
    closeJob(job);
    need(job.result() == NativeOnceResult::Failed && !job.stats().readbacksVerified && !job.stats().passed && !job.created(),
        "independently equal raw images do not fabricate successful Job completion after parent closure");
    need(state.geometry.closeNonBlocking() == S_OK,"all Job geometry bindings retire before shared service destruction"); state.geometryCreated = false;
    const auto closeStart = GetTickCount64();
    for (;;)
    {
        const auto hr = state.once.actual.cache.closeNonBlocking();
        if (hr == S_OK) { state.once.producer = nullptr; state.once.actual.cacheCreated = false; break; }
        need(hr == S_FALSE,"texture parent retirement stays healthy and explicit"); if (GetTickCount64()-closeStart >= 5000) throw std::runtime_error("combined final texture parent timeout"); Sleep(1);
    }
    return "{\"name\":\"both_parents_pressure_and_direct_retention\",\"completed\":true,\"rasters\":2,\"pixel_pairs\":1024,\"trim_i32\":[1,1,1],\"geometry_parent_i32\":[1,1,1],\"texture_parent_i32\":[1,1,1],\"job_close_i32\":[1,1,1],\"actual_job_tail_before\":0,\"actual_job_tail_after\":1,\"independent_downstream_tail_before\":0,\"independent_downstream_tail_after\":1,\"both_allocations_and_bindings_retained\":true,\"raw_images_equal\":true,\"vertex_image_changes\":true,\"cancelled_job_verified\":false,\"cancelled_job_submitted_success\":false,\"cleanup_order_job_geometry_texture\":true}";
}
struct CombinedDiagnostics
{
    std::uint64_t errors = 0, corruptions = 0, warnings = 0, unexpected = 0, discarded = 0; std::vector<std::string> messages;
    std::string json() const
    {
        std::ostringstream out; out << "{\"errors\":" << errors << ",\"corruptions\":" << corruptions << ",\"warnings\":" << warnings << ",\"unexpected_warnings\":" << unexpected <<
            ",\"discarded\":" << discarded << ",\"expected_id820_warnings\":" << combinedWarnings << ",\"messages\":[";
        for (std::size_t n = 0; n < messages.size(); ++n) { if (n) out << ','; out << messages[n]; } out << "]}"; return out.str();
    }
};
void combinedDiagnostics(ID3D12InfoQueue* info, std::vector<UINT64> boundaries, unsigned expected, CombinedDiagnostics& all)
{
    const auto count = info->GetNumStoredMessages(); const auto discarded = info->GetNumMessagesDiscardedByMessageCountLimit();
    need(count <= 8192 && !discarded,"complete bounded diagnostic queue survives until all actual parents close"); all.discarded += discarded;
    while (boundaries.size() < 4) boundaries.push_back(count); std::array<unsigned,4> warnings{};
    for (UINT64 index = 0; index < count; ++index)
    {
        SIZE_T size = 0; if (FAILED(info->GetMessage(index,nullptr,&size)) || size < sizeof(D3D12_MESSAGE) || size > 65536) throw std::runtime_error("invalid combined diagnostic size");
        std::vector<std::uint8_t> bytes(size); auto* message = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        if (FAILED(info->GetMessage(index,message,&size))) throw std::runtime_error("combined diagnostic read failed");
        unsigned family = 0; while (family < 3 && index >= boundaries[family]) ++family;
        std::ostringstream row; row << "{\"family\":" << family << ",\"id\":" << static_cast<unsigned>(message->ID) << ",\"severity\":" << static_cast<unsigned>(message->Severity) <<
            ",\"category\":" << static_cast<unsigned>(message->Category) << ",\"description\":" << quote(message->pDescription ? message->pDescription : "") << '}'; all.messages.push_back(row.str());
        all.errors += message->Severity == D3D12_MESSAGE_SEVERITY_ERROR; all.corruptions += message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION;
        if (message->Severity == D3D12_MESSAGE_SEVERITY_WARNING)
        { ++warnings[family]; ++all.warnings; all.unexpected += message->ID != D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE || message->Category != D3D12_MESSAGE_CATEGORY_EXECUTION; }
    }
    need(!all.errors && !all.corruptions && !all.unexpected && all.warnings == expected,"full raw queue accepts exactly declared actual raster warnings and no errors/corruption");
    if (expected == combinedWarnings) need(warnings == std::array<unsigned,4>{12,6,0,6},"all actual warnings match predeclared per-family raster inventory");
    info->ClearStoredMessages(); need(info->GetNumStoredMessages() == 0,"clear native storage only after complete raw serialization and strict validation");
}
}
int main(int argc, char** argv)
{
    std::filesystem::path output; bool gbv = false;
    for (int n = 1; n < argc; ++n) { const std::string arg = argv[n]; if (arg == "--output" && n+1 < argc) output = std::filesystem::u8path(argv[++n]); else if (arg == "--gpu-validation") gbv = true; else return 2; }
    if (output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string failure, status = "FAIL", adapter; int code = 1; std::vector<std::string> families; std::vector<UINT64> boundaries; CombinedDiagnostics debug;
    bool cleaned = false, terminalSkipped = false; unsigned actualJobs = 0, rasters = 0, verified = 0, rawPairs = 0;
    try
    {
        CombinedOwner owner; auto& state = owner.get(); auto& once = state.once;
        if (!once.actual.fixture.initialize(gbv,adapter)) { status = "NOT_RUN"; code = 77; failure = "Hardware/debug/validation unavailable"; }
        else
        {
            bool diagnosticAttempted = false;
            try
            {
                createPublicCache(once); ensureProducer(once); auto config = GrassGeometryCache::defaultConfig(); config.cpuBytes = 8192;
                config.copy.uploadBytes = 32768; config.copy.destinationBytes = 8*65536;
                need(state.geometry.create(once.actual.fixture.device(),once.actual.fixture.direct(),epoch,config) == S_OK,"create one persistent real geometry service alongside public source cache"); state.geometryCreated = true;
                for (unsigned family = 0; family < 4; ++family)
                {
                    const auto row = family == 0 ? coldAndHot(state) : family == 1 ? textureOnly(state) : family == 2 ? vertexPrepare(state) : bothParentsPending(state);
                    need(!state.terminal(),"no terminal query/destruction after any combined family"); boundaries.push_back(once.actual.fixture.info()->GetNumStoredMessages()); families.push_back(row);
                }
                actualJobs = state.acceptedJobs; rasters = once.rasterRecords; verified = state.verifiedJobs; rawPairs = state.rawCancelledPairs;
                need(actualJobs == 4 && rasters == combinedRasters && verified == 3 && rawPairs == 1 && once.jobs.size() == 4,"four real Jobs yield three internal passes one cancelled raw pair and exactly eight raster records");
                cleaned = state.close(); need(cleaned && !state.terminal(),"complete composite closes both parents in legal order before diagnostics");
                diagnosticAttempted = true; combinedDiagnostics(once.actual.fixture.info(),boundaries,combinedWarnings,debug); status = "PASS"; code = 0;
            }
            catch (...)
            {
                actualJobs = state.acceptedJobs; rasters = once.rasterRecords; verified = state.verifiedJobs; rawPairs = state.rawCancelledPairs;
                const bool before = state.terminal(); cleaned = !before && state.close(); const bool terminal = before || !cleaned || state.terminal(); terminalSkipped = terminal;
                if (terminal) owner.quarantine();
                else if (!diagnosticAttempted) { try { combinedDiagnostics(once.actual.fixture.info(),boundaries,rasters*3,debug); } catch (...) {} }
                throw;
            }
        }
    }
    catch (const std::exception& error) { failure = error.what(); }
    std::ostringstream rows; for (std::size_t n = 0; n < families.size(); ++n) { if (n) rows << ','; rows << families[n]; }
    const auto report = "{\"schema\":\"firedodo-native-combined-cache-gpu-v1\",\"status\":"+quote(status)+",\"adapter\":"+quote(adapter)+",\"checks\":"+std::to_string(checks)+
        ",\"gpu_validation\":"+(gbv ? "true" : "false")+",\"failure\":"+quote(failure)+",\"process_id\":"+std::to_string(GetCurrentProcessId())+
        ",\"viewer_contact\":false,\"normal_viewer_activation\":false,\"baseline_entry_executed\":false,\"lighting_requested\":false,\"single_persistent_combined_state\":true,\"raw_wrapper_destroyed_with_live_child\":false,\"pressure_input_kind\":\"INJECTED_POLICY_SAMPLE\",\"real_os_exhaustion_requested\":false,\"completed_families\":"+std::to_string(families.size())+
        ",\"actual_jobs\":"+std::to_string(actualJobs)+",\"internally_verified_jobs\":"+std::to_string(verified)+",\"cancelled_raw_image_pairs\":"+std::to_string(rawPairs)+",\"raster_records\":"+std::to_string(rasters)+
        ",\"cleanup_complete\":"+(cleaned ? "true" : "false")+",\"terminal_failure_diagnostics_skipped\":"+(terminalSkipped ? "true" : "false")+",\"families\":["+rows.str()+"],\"debug\":"+debug.json()+"}\n";
    try { writeNew(output,report); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } std::cout << report; return code;
}
