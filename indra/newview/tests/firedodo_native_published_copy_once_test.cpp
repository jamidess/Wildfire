// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual published COPY resource -> exclusive COMPUTE -> mip-sampled Once raster.
// Captured Linear source/cache identity stays immutable; draw policy is local.
// Public COPY remains sole inbox consumer; borrowed mode makes no private COPY.
#define FIREDODO_GEOMETRY_COPY_TEST_HOOKS
#define main firedodo_published_copy_reference_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main
#include "../firedodo_native_retained_once_renderer.h"
#include "../firedodo_native_finalized_once_textures.h"
#include <cmath>

namespace
{
constexpr std::uint64_t epoch = 73, ownerId = 991;
constexpr unsigned expectedRasterRecords = 6, expectedClearWarnings = expectedRasterRecords*3;
struct OnceState
{
    struct Actual
    {
        Fixture fixture;
        ViewerTextureInbox inbox{ViewerTextureInboxLimits{131072,4096,16,32,32}};
        NativeCopyTextureCache cache;
        std::vector<std::unique_ptr<GrassRenderer>> renderers;
        std::vector<std::array<CloudReadback,4>> images;
        bool cacheCreated = false;
    } actual;
    NativeTextureFinalizer* producer = nullptr;
    bool session = false, alienSession = false;
    ViewerTextureInbox rejectedInbox{ViewerTextureInboxLimits{4096,4096,2,2,32}};
    std::unique_ptr<NativeFinalizedTextureStream> rejectedStream;
    std::unique_ptr<NativeFinalizedOnceTextures> rejectedOwner;
    std::unique_ptr<NativeCopyQueue> alienCopy;
    std::unique_ptr<NativeTextureFinalizer> alienProducer;
    std::vector<NativePublishedCopySource> packets;
    std::vector<NativeTextureFinalizeTicket> tickets;
    std::vector<NativeFinalizedTexture> outputs;
    std::vector<std::pair<RetainedGrassOnceJob*,NativeTextureFinalizerTelemetry>> jobStarts;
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
        if (rejectedOwner && FAILED(rejectedOwner->failureReason())) return true;
        if (rejectedStream && FAILED(rejectedStream->failureReason())) return true;
        if (producer && FAILED(producer->failureReason())) return true;
        if (alienProducer && FAILED(alienProducer->failureReason())) return true;
        if (alienCopy && alienCopy->telemetry().poisoned) return true;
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
        actual.renderers.clear(); outputs.clear();
        for (auto& packet : packets) if (FAILED(packet.cancel())) return false;
        if (rejectedOwner && rejectedOwner->closeNonBlocking() != S_OK) return false;
        rejectedOwner.reset();
        if (rejectedStream && rejectedStream->closeNonBlocking() != S_OK) return false;
        rejectedStream.reset();
        if (producer)
        {
            for (auto& ticket : tickets) if (ticket.valid()) for (;;)
            {
                if (FAILED(producer->poll())) return false;
                const HRESULT hr = producer->cancelAndObserve(ticket);
                if (hr == S_OK) { ticket = {}; break; }
                if (FAILED(hr) || GetTickCount64()-start >= 5000) return false; Sleep(1);
            }
            if (session && producer->releaseBorrowedSession() != S_OK) return false;
            session = false;
        }
        if (alienProducer)
        {
            if (alienSession && alienProducer->releaseBorrowedSession() != S_OK) return false;
            alienSession = false;
            if (alienProducer->closeNonBlocking() != S_OK) return false;
            alienProducer.reset();
        }
        if (alienCopy)
        { if (alienCopy->closeNonBlocking() != S_OK) return false; alienCopy.reset(); }
        if (actual.cacheCreated) for (;;)
        {
            const HRESULT hr = actual.cache.closeNonBlocking();
            if (hr == S_OK) { actual.cacheCreated = false; producer = nullptr; break; }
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
    NativeCopyTextureCacheConfig config; config.slotCount = 1; config.uploadBytes = 32768;
    config.destinationBytes = 32*65536; config.cpuBytes = 131072; config.maxEntries = 16; config.maxVersions = 32;
    need(state.actual.cache.create(state.actual.fixture.device(),state.actual.fixture.direct(),epoch,state.actual.inbox,config) == S_OK,
        "public inbox has exactly the existing authoritative COPY-cache consumer");
    state.actual.cacheCreated = true; state.actual.inbox.configure(true,epoch);
    need(state.actual.cache.pump(1,0) == S_OK,"consume public initial reset without COPY admission");
}

// Independent pure f64 prefix-integral oracle, verbatim from stream fixture
// SHA256 d5b592bc21b95ab47e9003a38f03b14468cf51bb2ac8c193818631e4116da80b.
struct RefLevel { unsigned width = 0, height = 0; std::vector<double> values; };
using Reference = std::vector<RefLevel>;

// Independent continuous prefix integral: the shader uses integer overlap taps.
// Each f64 rectangle integral needs four cumulative samples; no shader filter is copied.
Reference makeReference(const SkyTextureSnapshot& source)
{
    const auto& input = source.mips[0]; Reference result;
    RefLevel base; base.width = input.width; base.height = input.height;
    for (const auto b : input.bytes) base.values.push_back(static_cast<double>(b)/255.0);
    result.push_back(std::move(base));
    while (result.back().width > 1 || result.back().height > 1)
    {
        const auto& a = result.back(); const auto w = a.width, h = a.height;
        std::vector<double> prefix(std::size_t(w+1)*(h+1)*4, 0);
        const auto at = [w](unsigned x, unsigned y, unsigned c) { return (std::size_t(y)*(w+1)+x)*4+c; };
        for (unsigned y = 1; y <= h; ++y) for (unsigned x = 1; x <= w; ++x) for (unsigned c = 0; c < 4; ++c)
            prefix[at(x,y,c)] = a.values[(std::size_t(y-1)*w+x-1)*4+c] + prefix[at(x-1,y,c)] +
                prefix[at(x,y-1,c)] - prefix[at(x-1,y-1,c)];
        const auto integral = [&](double x, double y, unsigned c)
        {
            const auto ix = (std::min)(static_cast<unsigned>(std::floor(x)), w);
            const auto iy = (std::min)(static_cast<unsigned>(std::floor(y)), h);
            const double fx = ix < w ? x-ix : 0, fy = iy < h ? y-iy : 0;
            double value = prefix[at(ix,iy,c)];
            if (fx > 0) value += fx*(prefix[at(ix+1,iy,c)]-prefix[at(ix,iy,c)]);
            if (fy > 0) value += fy*(prefix[at(ix,iy+1,c)]-prefix[at(ix,iy,c)]);
            if (fx > 0 && fy > 0) value += fx*fy*a.values[(std::size_t(iy)*w+ix)*4+c];
            return value;
        };
        RefLevel b; b.width = w > 1 ? w/2 : 1; b.height = h > 1 ? h/2 : 1;
        b.values.resize(std::size_t(b.width)*b.height*4);
        for (unsigned y = 0; y < b.height; ++y) for (unsigned x = 0; x < b.width; ++x)
        {
            const double x0 = double(x)*w/b.width, x1 = double(x+1)*w/b.width;
            const double y0 = double(y)*h/b.height, y1 = double(y+1)*h/b.height;
            for (unsigned c = 0; c < 4; ++c)
                b.values[(std::size_t(y)*b.width+x)*4+c] =
                    (integral(x1,y1,c)-integral(x0,y1,c)-integral(x1,y0,c)+integral(x0,y0,c))/((x1-x0)*(y1-y0));
        }
        result.push_back(std::move(b));
    }
    return result;
}

SkyTextureSnapshot publicTexture(OnceState& state, std::uint64_t resource = 0, bool invert = false)
{
    if (!resource) resource = ViewerTextureInbox::allocateResourceToken();
    std::vector<std::uint8_t> bytes(32*32*4);
    for (unsigned y = 0; y < 32; ++y) for (unsigned x = 0; x < 32; ++x)
    {
        auto* pixel = bytes.data()+(y*32+x)*4;
        pixel[0] = ((x/2+y/2)%2) ? 255 : 0;
        pixel[1] = ((x/8+y/4)%2) ? 255 : 0;
        pixel[2] = ((x+y)%2) ? 255 : 0;
        if (invert) for (unsigned channel = 0; channel < 3; ++channel) pixel[channel] = static_cast<std::uint8_t>(255-pixel[channel]);
        pixel[3] = 255; // This fixture proves coverage preservation, not alpha-coverage correction.
    }
    const auto previous = state.actual.inbox.pendingRevision(resource,epoch);
    auto prepared = state.actual.inbox.prepareRaw(resource,bytes.data(),bytes.size(),32,32,4);
    need(bool(prepared),"prepare bounded real32x32 endpoint source"); const auto revision = prepared.revision();
    std::fill(bytes.begin(),bytes.end(),std::uint8_t{0});
    need(state.actual.inbox.publish(std::move(prepared)),"real public source owns immutable bytes before publication");
    const auto start = GetTickCount64(); SkyTextureSnapshot out;
    for (;;)
    {
        need(SUCCEEDED(state.actual.cache.pump(2,32768)),"sole public COPY dispatcher is healthy");
        if (state.actual.cache.published(resource,out) && out.revision == revision) break;
        if (GetTickCount64()-start >= 5000) throw std::runtime_error("public32x32 publication timeout"); Sleep(1);
    }
    need(out.validate() == SkyTextureCheck::Ready && out.filter == SkyTextureFilter::Linear && out.mips.size() == 1 && revision > previous,
        "actual public cache publishes captured Linear base-only source"); return out;
}
SkyTextureSnapshot cpuReference(const SkyTextureSnapshot& source, unsigned firstLevel = 0, bool fullChain = true)
{
    const auto reference = makeReference(source); need(reference.size() == 6 && firstLevel < reference.size(),"independent32x32 f64 reference has six levels");
    SkyTextureSnapshot out = source; out.format = SkyTextureFormat::LinearRGBA32F; out.mips.clear();
    out.filter = fullChain ? SkyTextureFilter::Trilinear : SkyTextureFilter::Linear;
    const auto last = fullChain ? reference.size() : std::size_t(firstLevel+1); bool exact = true;
    for (std::size_t level = firstLevel; level < last; ++level)
    {
        const auto& input = reference[level]; SkyTextureMip mip; mip.width = input.width; mip.height = input.height;
        mip.bytes.resize(input.values.size()*sizeof(float));
        for (std::size_t channel = 0; channel < input.values.size(); ++channel)
        {
            const float value = static_cast<float>(input.values[channel]); exact = exact && double(value) == input.values[channel];
            std::memcpy(mip.bytes.data()+channel*sizeof(float),&value,sizeof(value));
        }
        out.mips.push_back(std::move(mip));
    }
    out.lastMip = static_cast<std::uint32_t>(out.mips.size()-1);
    need(exact && out.validate() == SkyTextureCheck::Ready,"CPU area reduction of POT endpoints is exactly representable float at every level"); return out;
}
GrassSnapshot scene(const SkyTextureSnapshot& texture, std::uint64_t revision, bool magnified = false)
{
    std::array<GrassVertex,4> vertices{}; const float span = magnified ? 3.f/32.f : 9.f/8.f;
    vertices[0].position = {-.75f,-.75f,.5f}; vertices[0].uv = {0,span};
    vertices[1].position = {-.75f,.75f,.5f}; vertices[1].uv = {0,0};
    vertices[2].position = {.75f,-.75f,.5f}; vertices[2].uv = {span,span};
    vertices[3].position = {.75f,.75f,.5f}; vertices[3].uv = {span,0};
    for (auto& vertex : vertices) { vertex.normal = {0,0,1}; vertex.color = {128,255,64,255}; }
    const std::array<std::uint32_t,6> indices{0,2,1,2,3,1}; GrassDrawSource draw;
    draw.resource = 1001; draw.revision = revision; draw.vertices = vertices.data(); draw.vertexCount = vertices.size();
    draw.indices = indices.data(); draw.indexCount = indices.size(); draw.texture = &texture;
    GrassSnapshot out; need(out.capture({40,epoch,ownerId,revision},&draw,1) == GrassCheck::Ready,
        "exact bounded12x12 quad captures real source identity and UV derivative"); return out;
}
RetainedOnceKey key(std::uint64_t id, NativeOnceKind kind = NativeOnceKind::Simple)
{ return {id,ownerId,epoch,kind}; }
NativeFinalizedOnceTextureConfig configuration(NativeFinalizedSamplingPolicy policy)
{
    NativeFinalizedOnceTextureConfig config; config.samplingPolicy = policy; config.sourceMode = NativeFinalizedOnceTextureSource::PublishedCopy; config.maxSourceBytes = 4096;
    config.maxOutputBytes = 8*65536; config.copyUploadBytes = 32768; config.copyDestinationBytes = 4*65536; config.maxSources = 2; return config;
}
RetainedGrassOnceJob& accept(OnceState& state, RetainedOnceKey id, const SkyTextureSnapshot& texture,
    NativeFinalizedSamplingPolicy policy, bool magnified = false)
{
    auto owned = std::make_unique<RetainedGrassOnceJob>(); auto& job = *owned; state.jobs.push_back(std::move(owned));
    auto config = configuration(policy); const auto source = scene(texture,id.requestId,magnified); const auto view = camera();
    const auto hash = skyTextureContentRevision(texture);
    const auto before = state.producer->telemetry();
    need(job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,
        id,40,41,160,1,source,view,nullptr,nullptr,true,&config) == S_OK,"actual Once accepts explicit finalized sampling policy without lighting");
    state.jobStarts.emplace_back(&job,before);
    config.sourceMode = NativeFinalizedOnceTextureSource::FrozenCpu;
    config.samplingPolicy = policy == NativeFinalizedSamplingPolicy::GeneratedTrilinear ? NativeFinalizedSamplingPolicy::PreserveCaptured : NativeFinalizedSamplingPolicy::GeneratedTrilinear;
    need(job.finalizedTextures() && job.finalizedTextures()->telemetry().samplingPolicy == policy && job.stats().textureSamplingPolicy == policy && job.stats().textureSourceMode == NativeFinalizedOnceTextureSource::PublishedCopy &&
        job.finalizedTextures()->telemetry().sourceMode == NativeFinalizedOnceTextureSource::PublishedCopy,
        "owner copies policy at accept; later caller config mutation cannot change prepared draw");
    need(job.request() && job.request()->source() && skyTextureContentRevision(job.request()->source()->textures()[0]) == hash &&
        skyTextureContentRevision(texture) == hash && !job.request()->texturesForAdoption()->created() && state.actual.cache.queue().telemetry().consumerHolds == 1 && state.actual.cache.queue().telemetry().sourcePins == 1 && state.actual.cache.queue().telemetry().exclusiveReads == 0,
        "published-source mode preserves exact captured CPU hash and releases unused early DIRECT lease after pinning"); return job;
}
NativeOnceResult poll(OnceState& state, RetainedGrassOnceJob& job, RetainedOnceKey id, std::uint64_t frame)
{ state.actual.fixture.markExternalExecutionPossible(); return job.poll(id,epoch,frame); }
void closeJob(RetainedGrassOnceJob& job)
{
    const auto start = GetTickCount64();
    for (;;)
    {
        const HRESULT hr = job.closeNonBlocking(); if (hr == S_OK) break;
        if (FAILED(hr) || GetTickCount64()-start >= 5000) throw std::runtime_error("sampling Once close timeout/failure"); Sleep(1);
    }
    need(!job.created(),"safe close releases renderer then finalized session then retained source");
}
void waitJob(OnceState& state, RetainedGrassOnceJob& job, RetainedOnceKey id, std::uint64_t frame = 42)
{
    const auto start = GetTickCount64();
    for (;;)
    {
        const auto result = poll(state,job,id,frame++);
        if (GetTickCount64()-start >= 45000 || (result != NativeOnceResult::Submitted && frame >= 160) ||
            (result != NativeOnceResult::Pending && result != NativeOnceResult::Submitted))
            throw std::runtime_error(std::string("sampling Once wait phase=")+retainedOncePhaseName(job.stats().phase)+" hr="+
                std::to_string(static_cast<std::int32_t>(job.stats().failure))+" frame="+std::to_string(frame));
        if (result == NativeOnceResult::Submitted) break; Sleep(1);
    }
    ++state.rasterRecords;
    need(job.stats().passed && job.stats().gbufferVerified && job.stats().readbacksVerified && !job.stats().lightingRequested,
        "actual Once has retired finite raster and readbacks without optional lighting");
}
Com<ID3D12Fence> geometryGate(OnceState& state, RetainedGrassOnceJob& job)
{
    Com<ID3D12Fence> gate; ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)),"fresh geometry gate");
    state.geometryGates.push_back(gate); auto* queue = job.request()->geometry()->copyQueueForTesting();
    need(queue && queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_COPY,"real request COPY geometry queue"); ok(queue->Wait(gate.Get(),1),"block actual geometry COPY"); return gate;
}
Com<ID3D12Fence> postGate(OnceState& state, RetainedGrassOnceJob& job)
{
    Com<ID3D12Fence> gate; ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)),"fresh post gate");
    state.postGates.push_back(gate); ok(job.finalizedTextures()->postQueue()->Wait(gate.Get(),1),"block actual mip COMPUTE"); return gate;
}
std::size_t control(OnceState& state, const SkyTextureSnapshot& texture, RetainedOnceKey id, bool magnified = false)
{
    auto renderer = std::make_unique<GrassRenderer>(); TerrainPipelineConfig config; config.layout = CloudTargetLayout::ViewerHDR;
    const auto source = scene(texture,id.requestId,magnified); const auto view = camera();
    const auto mode = id.kind == NativeOnceKind::Simple ? TexturedMeshMode::OpaqueSimple : TexturedMeshMode::GrassMask;
    need(renderer->create(state.actual.fixture.device(),state.actual.fixture.direct(),config,source,nullptr,mode) == S_OK,
        "independent CPUfloat oracle uses same actual shader and ViewerHDR target formats");
    state.actual.renderers.push_back(std::move(renderer)); state.actual.images.emplace_back(); const auto index = state.actual.renderers.size()-1;
    auto& out = *state.actual.renderers[index]; need(out.record(source,view) == S_OK,"record CPUfloat fullchain or rebased reference raster"); ++state.rasterRecords;
    for (unsigned plane = 0; plane < 4; ++plane)
    {
        auto* image = plane == 3 ? out.depthOutput() : out.output(plane);
        ok(state.actual.images[index][plane].create(state.actual.fixture.device(),image,16,16),"whole-plane reference readback");
        ok(state.actual.images[index][plane].record(out.readbackCommands(),image),"record whole-plane reference copy");
    }
    state.actual.fixture.markExternalExecutionPossible(); need(out.submit() == S_OK && state.actual.fixture.drain() && out.ready() == S_OK,
        "CPU reference raster and every copy complete before mapping"); return index;
}
void compare(OnceState& state, RetainedGrassOnceJob& job, std::size_t index)
{
    for (unsigned plane = 0; plane < 4; ++plane)
    {
        bool same = false; const auto* image = job.readback(plane);
        need(image && image->comparePixelBits(state.actual.images[index][plane],true,same) == S_OK && same,
            "all actual MRT/depth pixel bits equal independent f64-generated float reference");
    }
    const auto& stats = job.stats();
    need(stats.depthActivePixels == 144 && stats.rasterCoveragePixels == 144 && stats.normalMaterialAlphaPixels == 144 &&
        stats.gbuffer[0].finite && stats.gbuffer[2].finite && stats.gbuffer[0].nonzeroPixels > 0 && stats.gbuffer[0].nonzeroPixels <= 144,
        "actual12x12 material coverage has144 depth pixels and112 clear background pixels");
}
void samplers(OnceState& state, RetainedGrassOnceJob& job, const SkyTextureSnapshot& source, NativeFinalizedSamplingPolicy policy)
{
    NativeCachedTextureLease raw; D3D12_SAMPLER_DESC draw{};
    need(job.renderer() && job.renderer()->usesFinalizedTextures() && job.renderer()->usesCopyGeometry() &&
        job.renderer()->finalizedTextureView(0,raw) == S_OK && job.renderer()->finalizedDrawSampler(0,draw) == S_OK,
        "real Once renderer adopts finalized textures, COPY geometry and frozen draw sampler");
    need(raw.version == source.revision && raw.srv.Texture2D.MipLevels == 6 && raw.srv.Format == DXGI_FORMAT_R32G32B32A32_FLOAT &&
        raw.sampler.Filter == D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT && raw.sampler.MaxLOD == 0,
        "full six-level resource keeps original raw cache Linear/MaxLOD0 contract");
    auto expected = raw.sampler; if (policy == NativeFinalizedSamplingPolicy::GeneratedTrilinear) { expected.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR; expected.MaxLOD = 5; }
    need(std::memcmp(&expected,&draw,sizeof(draw)) == 0 && job.renderer()->finalizedSamplingPolicy() == policy &&
        skyTextureContentRevision(job.request()->source()->textures()[0]) == skyTextureContentRevision(source),
        "only derived draw Filter/MaxLOD change; all other fields, policy and source identity remain exact");
    const auto stats = job.finalizedTextures()->telemetry(); const NativeTextureFinalizerTelemetry* before = nullptr;
    for (const auto& row : state.jobStarts) if (row.first == &job) before = &row.second;
    need(before && stats.tailObserved && stats.submittedTails == 1 && stats.unusedTails == 0 && stats.stream.finalizer.borrowedSource &&
        stats.stream.finalizer.copy.copySubmissions == 0 && stats.stream.finalizer.copy.uploadCapacityBytes == 0 &&
        stats.stream.finalizer.sourceCopy.copySubmissions == before->sourceCopy.copySubmissions &&
        stats.stream.finalizer.borrowedAdmissions-before->borrowedAdmissions == 1 &&
        stats.stream.finalizer.baseDispatches-before->baseDispatches == 1 && stats.stream.finalizer.mipDispatches-before->mipDispatches == 5 &&
        state.actual.cache.queue().telemetry().registeredConsumers == 2,
        "same persistent cache producer generates complete mips from public resource with zero private COPY/arena");
}
void different(const CloudReadback* a, const CloudReadback* b, const char* message)
{ bool same = true; need(a && b && a->comparePixelBits(*b,true,same) == S_OK && !same,message); }


void ensureProducer(OnceState& state)
{
    NativeTextureFinalizer* producer = nullptr;
    need(state.actual.cache.ensurePublishedFinalizer(producer) == S_OK && producer &&
        (!state.producer || state.producer == producer),"cache lazily owns one persistent borrowed finalizer"); state.producer = producer;
    const auto stats = producer->telemetry();
    need(producer->borrowedCopyOwner() == &state.actual.cache.queue() && stats.borrowedSource && !producer->copyQueue() &&
        stats.copy.copySubmissions == 0 && stats.copy.uploadCapacityBytes == 0 && stats.copy.residentDestinationBytes == 0 &&
        state.actual.cache.queue().telemetry().registeredConsumers == 2,"borrowed producer owns no private COPY arena/queue and registers one persistent COMPUTE timeline");
}
void openSession(OnceState& state)
{
    ensureProducer(state); need(!state.session && state.producer->acquireBorrowedSession() == S_OK,"one explicit borrowed session acquired"); state.session = true;
}
void endSession(OnceState& state)
{
    state.outputs.clear(); need(state.producer->poll() == S_OK && state.producer->releaseBorrowedSession() == S_OK,"completed tokens and jobs released before session closes"); state.session = false;
}
std::size_t pinSource(OnceState& state, const SkyTextureSnapshot& source)
{
    state.packets.emplace_back(); auto& packet = state.packets.back();
    need(state.actual.cache.pinPublishedSource(source,packet) == S_OK && packet.queue() == &state.actual.cache.queue() && packet.validateLogical() == S_OK &&
        packet.snapshot().resource == source.resource && packet.snapshot().revision == source.revision &&
        skyTextureContentRevision(packet.snapshot()) == skyTextureContentRevision(source),"typed neutral pin captures exact logical CPU interpretation and physical public COPY owner");
    const auto& physical = packet.physicalView(); const auto ticket = packet.physicalTicket();
    need(physical.texture && physical.ticket.owner == ticket.owner && physical.ticket.serial == ticket.serial &&
        physical.ticket.deviceEpoch == epoch && physical.srv.Format == DXGI_FORMAT_R8G8B8A8_UNORM && physical.srv.Texture2D.MipLevels == 1 &&
        physical.copyCompletion.valid(),"typed neutral pin freezes exact published physical ticket/resource, not a raw-pointer GPU right"); return state.packets.size()-1;
}
std::size_t enqueue(OnceState& state, std::size_t packetIndex)
{
    const auto source = state.packets[packetIndex].snapshot(); NativeTextureFinalizeTicket ticket;
    NativeTextureFinalizePlan plan; plan.mipMode = NativeTextureMipMode::FullChainAreaBox;
    need(state.producer->enqueueBorrowed(state.packets[packetIndex],source.resource,source.revision,plan,ticket) == S_OK && ticket.valid(),
        "borrowed admission consumes only the exact neutral source pin and creates no CPU upload"); state.tickets.push_back(ticket); return state.tickets.size()-1;
}
std::size_t waitOutput(OnceState& state, std::size_t index)
{
    NativeFinalizedTexture output; const auto start = GetTickCount64();
    for (;;)
    {
        need(state.producer->pump(0,1) == S_OK,"bounded borrowed COMPUTE pump has no private COPY phase");
        const HRESULT hr = state.producer->takeCompleted(state.tickets[index],output);
        if (hr == S_OK) break;
        need(hr == E_PENDING && !output.valid(),"pending borrowed producer never exports incomplete output");
        if (GetTickCount64()-start >= 5000) throw std::runtime_error("borrowed output timeout"); Sleep(1);
    }
    state.tickets[index] = {}; need(output.valid(),"observed owned COMPUTE completion mints opaque output");
    state.outputs.push_back(std::move(output)); return state.outputs.size()-1;
}
void readAllMips(OnceState& state, std::size_t index, const SkyTextureSnapshot& source)
{
    const auto& output = state.outputs[index]; const auto& info = output.info();
    need(info.sourceResource == source.resource && info.sourceRevision == source.revision && info.mipLevels == 6 &&
        info.completion.timeline == state.producer->sourceConsumerTimeline() && info.state == D3D12_RESOURCE_STATE_COMMON,
        "opaque output identifies exact logical source and actual persistent COMPUTE completion domain");
    const auto read = state.actual.fixture.copyTexture(output.resource()); need(state.actual.fixture.drain(),"actual DIRECT mip readback completes while token remains owned");
    const auto reference = cpuReference(source); state.actual.fixture.checkPixels(read,reference);
    need(read.footprints.size() == 6 && state.producer->telemetry().copy.copySubmissions == 0,"all1365 mip texels match independent f64 float chain with no private source COPY");
}
std::string sourceOrdering(OnceState& state)
{
    (void)ViewerTextureInbox::allocateResourceToken(); // Deliberately separate logical IDs from physical cache slot IDs.
    const auto source = publicTexture(state); openSession(state);
    need(state.producer->acquireBorrowedSession() == S_FALSE,"second simultaneous borrowed session is rejected without growing timelines");
    const auto busyBefore = state.actual.cache.queue().telemetry();
    state.rejectedInbox.configure(true,epoch); NativeFinalizedTextureStreamConfig busyConfig;
    busyConfig.maxEntries = 1; busyConfig.frozenSourceOnly = true; busyConfig.externalFinalizer = state.producer;
    state.rejectedStream = std::make_unique<NativeFinalizedTextureStream>();
    need(state.rejectedStream->create(state.actual.fixture.device(),epoch,state.rejectedInbox,busyConfig) == E_PENDING &&
        state.rejectedStream->telemetry().epoch == 0 && !state.rejectedStream->copyQueue() && !state.rejectedStream->postQueue(),
        "busy producer rejects Stream.create with E_PENDING before publishing any stream state");
    state.rejectedOwner = std::make_unique<NativeFinalizedOnceTextures>(); const auto ownerConfig = configuration(NativeFinalizedSamplingPolicy::GeneratedTrilinear);
    need(state.rejectedOwner->create(state.actual.fixture.device(),state.actual.fixture.direct(),epoch,{source},ownerConfig,&state.actual.cache) == E_PENDING &&
        !state.rejectedOwner->created() && !state.rejectedOwner->directFenceForTesting(),
        "busy producer rejects Owner.create with E_PENDING before creating an owned DIRECT fence");
    const auto busyAfter = state.actual.cache.queue().telemetry();
    need(state.producer->telemetry().borrowedSession && busyAfter.sourcePins == busyBefore.sourcePins && busyAfter.exclusiveReads == busyBefore.exclusiveReads &&
        busyAfter.consumerHolds == busyBefore.consumerHolds && busyAfter.registeredConsumers == busyBefore.registeredConsumers,
        "rejected creates leave the original active session and public source holds unchanged");
    NativeCopyConsumerLease direct; NativeCopyTextureView before;
    need(state.actual.cache.acquire(source.resource,source.revision,direct,before) == S_OK && before.ticket.resource != source.resource,"prior DIRECT reader acquires exact physical N before neutral intent");
    state.actual.fixture.blockConsumer(2); const auto sourceRead = state.actual.fixture.copyTexture(before.texture); CompletionPoint directCompletion;
    need(state.actual.cache.seal(direct,directCompletion) == S_OK && directCompletion.timeline == state.actual.cache.consumerKey(),
        "actual registered DIRECT seal follows real gated source read"); direct = {};
    const auto packetIndex = pinSource(state,source); const auto physical = state.packets[packetIndex].physicalView();
    need(physical.texture == before.texture && physical.ticket.owner == before.ticket.owner && physical.ticket.serial == before.ticket.serial,
        "neutral packet truly reuses published public source N resource and owner serial");
    const auto beforePost = state.producer->telemetry().postSubmissions; const auto ticket = enqueue(state,packetIndex);
    need(state.producer->pump(0,1) == S_OK && state.producer->telemetry().postSubmissions == beforePost,
        "prior actual DIRECT read blocks exclusive COMPUTE promotion before any Execute");
    NativeCopyConsumerLease rejected; NativeCopyTextureView rejectedView;
    need(state.actual.cache.acquire(source.resource,source.revision,rejected,rejectedView) == S_FALSE && !rejected.valid(),
        "exclusive-read intent blocks new DIRECT readers before promotion, preventing starvation");
    Com<ID3D12Fence> gate; ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)),"fresh persistent COMPUTE test gate"); state.postGates.push_back(gate);
    ok(state.producer->postQueue()->Wait(gate.Get(),1),"hold actual borrowed COMPUTE queue");
    state.actual.fixture.releaseConsumer(); need(state.actual.fixture.drain(),"actual old DIRECT source read and seal complete before promotion"); state.actual.fixture.checkPixels(sourceRead,source);
    const auto start = GetTickCount64();
    while (state.producer->telemetry().postSubmissions == beforePost)
    { need(state.producer->pump(0,1) == S_OK,"promote exact N after observed prior DIRECT completion"); if (GetTickCount64()-start >= 5000) throw std::runtime_error("exclusive promotion timeout"); Sleep(1); }
    const auto held = state.actual.cache.queue().telemetry();
    need(held.sourcePins == 0 && held.exclusiveReads == 1 && state.actual.cache.acquire(source.resource,source.revision,rejected,rejectedView) == S_FALSE && !rejected.valid(),
        "sealed but actually pending COMPUTE read excludes subsequent DIRECT state transitions");
    const auto next = publicTexture(state,source.resource,true); NativeCopyTextureView retired;
    need(next.revision > source.revision && state.actual.cache.queue().ready(before.ticket,retired) == S_FALSE &&
        state.actual.cache.queue().telemetry().retiredVersions == held.retiredVersions,
        "N+1 publishes while retired physical N remains retained by actual COMPUTE requirements");
    ok(gate->Signal(1),"release borrowed source COMPUTE gate"); const auto output = waitOutput(state,ticket); readAllMips(state,output,source);
    const auto neutralNext = pinSource(state,next); const auto nextPhysical = state.packets[neutralNext].physicalTicket();
    const auto newest = publicTexture(state,next.resource,false); NativeCopyTextureView oldNeutral;
    need(newest.revision > next.revision && state.packets[neutralNext].valid() && state.actual.cache.queue().ready(nextPhysical,oldNeutral) == S_FALSE,
        "exact neutral N+1 pin remains owned after N+2 retires its physical version before promotion");
    const auto nextTicket = enqueue(state,neutralNext); const auto nextOutput = waitOutput(state,nextTicket); readAllMips(state,nextOutput,next);
    need(state.producer->telemetry().copy.copySubmissions == 0 && state.actual.cache.queue().telemetry().exclusiveReads == 0,
        "both physical revisions finish without private reupload or lingering exclusive read");
    endSession(state);
    return "{\"name\":\"exact_source_queue_order_and_n1\",\"completed\":true,\"same_public_physical_resource\":true,\"logical_physical_ids_distinct\":true,\"direct_before_compute_ordered\":true,\"intent_prevents_new_direct\":true,\"compute_excludes_new_direct\":true,\"retiring_n_survives_n1\":true,\"retired_neutral_pin_promotes_exact_revision\":true,\"all_mip_float_bits_equal\":true,\"mip_levels\":6,\"texels_per_chain\":1365,\"private_source_copies\":0,\"private_upload_capacity\":0,\"second_session_rejected\":true,\"busy_stream_create_rejected\":true,\"busy_owner_create_rejected\":true,\"busy_create_no_pin_or_fence\":true}";
}
std::string onceParity(OnceState& state)
{
    for (unsigned simple = 0; simple < 2; ++simple)
    {
        const auto source = publicTexture(state); const auto id = key(801+simple,simple ? NativeOnceKind::Simple : NativeOnceKind::Grass);
        auto& job = accept(state,id,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear);
        if (!simple)
        {
            auto heldGeometry = geometryGate(state,job); need(poll(state,job,id,42) == NativeOnceResult::Pending,"actual borrowed Once waits behind geometry");
            const auto beforeFrame = job.finalizedTextures()->telemetry(); need(poll(state,job,id,42) == NativeOnceResult::Pending,"repeat same-frame borrowed Once poll remains pending");
            const auto repeated = job.finalizedTextures()->telemetry();
            need(beforeFrame.admissionPumps == repeated.admissionPumps && beforeFrame.stream.finalizer.postSubmissions == repeated.stream.finalizer.postSubmissions,
                "same-frame borrowed Once polls never re-admit producer work"); ok(heldGeometry->Signal(1),"release borrowed Once geometry");
        }
        waitJob(state,job,id,43); samplers(state,job,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear);
        const auto reference = control(state,cpuReference(source),id); compare(state,job,reference);
        if (simple)
        {
            const auto base = control(state,cpuReference(source,0,false),id);
            different(job.readback(0),&state.actual.images[base][0],"actual reused-source Simple minification differs from MaxLOD0 CPU base witness");
        }
        closeJob(job); need(!state.producer->telemetry().borrowedSession,"Once close releases sole source producer session before next actual Job");
    }
    return "{\"name\":\"actual_once_grass_simple_sampling\",\"completed\":true,\"all_pixel_bits_equal\":true,\"actual_once_jobs\":2,\"planes\":4,\"pixels_per_plane\":256,\"active_depth\":144,\"clear_pixels\":112,\"footprint\":3,\"simple_differs_base\":true,\"same_frame_admission_cap\":true,\"alpha_source\":1,\"alpha_coverage_correction_qualified\":false,\"private_source_copies\":0,\"raw_max_lod\":0,\"draw_max_lod\":5}";
}

void cancelTicket(OnceState& state, std::size_t index)
{
    const auto start = GetTickCount64();
    for (;;)
    {
        need(state.producer->poll() == S_OK,"observe real producer completion during cancellation");
        const HRESULT hr = state.producer->cancelAndObserve(state.tickets[index]);
        if (hr == S_OK) { state.tickets[index] = {}; return; }
        need(hr == S_FALSE,"only actual pending post may defer cancellation");
        if (GetTickCount64()-start >= 5000) throw std::runtime_error("borrowed cancellation timeout"); Sleep(1);
    }
}
std::string admissionGuards(OnceState& state)
{
    const auto source = publicTexture(state); openSession(state); NativeTextureFinalizePlan plan; plan.mipMode = NativeTextureMipMode::FullChainAreaBox;
    NativePublishedCopySource altered; auto changed = source; changed.mips[0].bytes[0] ^= 255;
    const auto beforePins = state.actual.cache.queue().telemetry().sourcePins;
    need(state.actual.cache.pinPublishedSource(changed,altered) == E_INVALIDARG && !altered.created() && state.actual.cache.queue().telemetry().sourcePins == beforePins,
        "same logical revision with altered CPU payload cannot mint a physical source pin");
    const auto index = pinSource(state,source); NativeTextureFinalizeTicket rejected;
    need(state.producer->enqueueBorrowed(state.packets[index],0,source.revision,plan,rejected) == E_INVALIDARG && !rejected.valid() && state.packets[index].valid(),
        "ordinary invalid-output rejection preserves caller's unsubmitted neutral pin");
    state.alienCopy = std::make_unique<NativeCopyQueue>(); NativeCopyQueueConfig copy; copy.deviceEpoch = epoch; copy.slotCount = 1; copy.uploadBytes = 32768; copy.destinationBytes = 4*65536; copy.maxVersions = 2;
    need(state.alienCopy->create(state.actual.fixture.device(),copy) == S_OK,"separate actual COPY owner for authenticated wrong-owner rejection");
    state.alienProducer = std::make_unique<NativeTextureFinalizer>(); NativeTextureFinalizerConfig config; config.sourceCopy.deviceEpoch = epoch;
    need(state.alienProducer->createBorrowed(state.actual.fixture.device(),*state.alienCopy,config) == S_OK && state.alienProducer->acquireBorrowedSession() == S_OK,
        "separate borrowed producer uses its own physical owner"); state.alienSession = true;
    need(state.alienProducer->enqueueBorrowed(state.packets[index],source.resource,source.revision,plan,rejected) == E_INVALIDARG && !rejected.valid() && state.packets[index].valid(),
        "valid source packet from another COPY owner cannot be adopted or consumed");
    need(state.alienProducer->releaseBorrowedSession() == S_OK && state.alienProducer->closeNonBlocking() == S_OK,"unused alternate producer closes before its queue"); state.alienSession = false; state.alienProducer.reset();
    need(state.alienCopy->closeNonBlocking() == S_OK,"unused alternate queue closes with zero source submissions"); state.alienCopy.reset();
    const auto first = enqueue(state,index); auto stale = state.tickets[first]; ++stale.deviceEpoch;
    need(state.producer->cancelAndObserve(stale) == E_INVALIDARG,"stale epoch cannot cancel another authenticated finalizer job"); stale = state.tickets[first]; ++stale.owner;
    need(state.producer->cancelAndObserve(stale) == E_INVALIDARG,"wrong owner cannot cancel exact live job");
    const auto second = enqueue(state,pinSource(state,source)); const auto overflow = pinSource(state,source);
    need(state.producer->enqueueBorrowed(state.packets[overflow],source.resource,source.revision,plan,rejected) == S_FALSE && !rejected.valid() && state.packets[overflow].valid(),
        "bounded two-job pressure preserves third neutral pin without hidden fallback or post Execute");
    need(state.packets[overflow].cancel() == S_OK && !state.packets[overflow].valid(),"caller explicitly cancels rejected capacity pin"); cancelTicket(state,first); cancelTicket(state,second); endSession(state);
    // Both invalid modes fail at Job admission, before source ownership exists.
    for (unsigned bad = 0; bad < 2; ++bad)
    {
        auto owned = std::make_unique<RetainedGrassOnceJob>(); auto& job = *owned; state.jobs.push_back(std::move(owned));
        auto cfg = configuration(NativeFinalizedSamplingPolicy::GeneratedTrilinear); if (!bad) cfg.sourceMode = static_cast<NativeFinalizedOnceTextureSource>(2);
        const auto id = key(820+bad); const auto packet = scene(source,id.requestId); const auto view = camera(); const auto before = state.producer->telemetry().borrowedAdmissions;
        need(job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,id,40,41,160,1,packet,view,nullptr,nullptr,bad == 0,&cfg) == E_INVALIDARG &&
            !job.created() && !job.finalizedTextures() && state.producer->telemetry().borrowedAdmissions == before,
            "invalid source mode or PublishedCopy without generation rejects before producer admission"); closeJob(job);
    }
    return "{\"name\":\"source_identity_and_bounded_admission\",\"completed\":true,\"payload_mismatch_rejected\":true,\"wrong_copy_owner_rejected\":true,\"stale_epoch_and_owner_rejected\":true,\"capacity_rejection_preserves_pin\":true,\"invalid_source_mode_rejected\":true,\"without_generation_rejected\":true,\"private_source_copies\":0}";
}
std::string cancellationGuards(OnceState& state)
{
    const auto source = publicTexture(state); openSession(state); const auto ticket = enqueue(state,pinSource(state,source));
    Com<ID3D12Fence> gate; ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)),"fresh source COMPUTE cancellation gate"); state.postGates.push_back(gate);
    ok(state.producer->postQueue()->Wait(gate.Get(),1),"hold real source conversion before completion"); const auto count = state.producer->telemetry().postSubmissions; const auto start = GetTickCount64();
    while (state.producer->telemetry().postSubmissions == count)
    { need(state.producer->pump(0,1) == S_OK,"submit borrowed work for actual cancellation test"); if (GetTickCount64()-start >= 5000) throw std::runtime_error("cancellation post timeout"); Sleep(1); }
    const auto bytes = state.producer->telemetry().outputBytes;
    for (unsigned n = 0; n < 3; ++n) need(state.producer->cancelAndObserve(state.tickets[ticket]) == S_FALSE,"cancel cannot free executing borrowed source/output before actual post completion");
    need(bytes > 0 && state.producer->telemetry().outputBytes == bytes && state.actual.cache.queue().telemetry().exclusiveReads == 1,
        "cancel retains exact exclusive source and output charge behind COMPUTE gate");
    ok(gate->Signal(1),"release cancellation post gate"); cancelTicket(state,ticket); endSession(state);
    for (unsigned reason = 0; reason < 3; ++reason)
    {
        const auto input = publicTexture(state); const auto id = key(830+reason); auto& job = accept(state,id,input,NativeFinalizedSamplingPolicy::GeneratedTrilinear); auto geometry = geometryGate(state,job);
        const auto before = state.producer->telemetry().postSubmissions;
        if (reason == 0) state.actual.inbox.remove(input.resource);
        if (reason == 1) { state.actual.inbox.configure(false,epoch); state.actual.inbox.configure(true,epoch); }
        if (reason < 2) need(state.actual.cache.pump(1,32768) == S_FALSE,"sole public consumer durably dispatches event-only Remove/Reset");
        need(poll(state,job,id,reason == 2 ? 160 : 42) == NativeOnceResult::Failed && !job.stats().gbufferSubmitted && state.producer->telemetry().postSubmissions == before,
            "Remove, same-epoch Reset or fixed deadline rejects borrowed Once before COMPUTE/raster Execute");
        const auto expected = reason == 0 ? RetainedOnceFailure::Removed : reason == 1 ? RetainedOnceFailure::Reset : RetainedOnceFailure::Expired;
        need(job.request() && job.request()->failureReason() == expected,"borrowed source path preserves typed public freshness failure");
        ok(geometry->Signal(1),"release cancelled request's geometry COPY gate"); closeJob(job);
        need(state.actual.cache.queue().telemetry().sourcePins == 0 && state.actual.cache.queue().telemetry().exclusiveReads == 0 && !state.producer->telemetry().borrowedSession,
            "safe cancellation returns neutral pins and producer session without invented GPU completion");
    }
    return "{\"name\":\"cancel_post_remove_reset_deadline\",\"completed\":true,\"blocked_cancel_i32\":[1,1,1],\"exclusive_source_retained\":true,\"output_charge_retained\":true,\"durable_remove\":true,\"same_epoch_reset\":true,\"fixed_deadline\":true,\"stopped_before_execute\":true,\"source_holds_released_safely\":true}";
}
std::string sequentialSessions(OnceState& state)
{
    const auto source = publicTexture(state); auto* fixed = state.producer; const auto before = fixed->telemetry();
    for (unsigned session = 0; session < 8; ++session)
    {
        openSession(state); const auto index = enqueue(state,pinSource(state,source)); (void)waitOutput(state,index); endSession(state);
        const auto telemetry = state.actual.cache.queue().telemetry();
        need(state.producer == fixed && telemetry.registeredConsumers == 2 && telemetry.sourcePins == 0 && telemetry.exclusiveReads == 0 &&
            !fixed->telemetry().borrowedSession && fixed->telemetry().liveJobs == 0 && fixed->telemetry().liveOutputs == 0,
            "eight sequential sessions retain one producer/two timelines with no source, output or session leak");
    }
    const auto after = fixed->telemetry(); need(after.borrowedAdmissions-before.borrowedAdmissions == 8 && after.baseDispatches-before.baseDispatches == 8 &&
        after.mipDispatches-before.mipDispatches == 40 && after.copy.copySubmissions == 0,"all eight real conversions reuse public COPY with no private upload");
    return "{\"name\":\"eight_persistent_producer_sessions\",\"completed\":true,\"sessions\":8,\"registered_consumers\":2,\"same_producer\":true,\"source_pin_leaks\":0,\"exclusive_read_leaks\":0,\"live_outputs_after\":0,\"private_source_copies\":0}";
}
std::string closeDirect(OnceState& state)
{
    const auto source = publicTexture(state); const auto id = key(840); auto& job = accept(state,id,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear);
    state.actual.fixture.blockConsumer(3); std::uint64_t frame = 42; const auto start = GetTickCount64();
    while (!job.stats().gbufferSubmitted)
    {
        if (poll(state,job,id,frame++) != NativeOnceResult::Pending || frame >= 160 || GetTickCount64()-start >= 45000) throw std::runtime_error("held borrowed Once output submission timeout"); Sleep(1);
    }
    ++state.rasterRecords; auto* owner = job.finalizedTextures(); const auto before = owner->telemetry(); Com<ID3D12Fence> tail = owner->directFenceForTesting();
    need(before.tailIssued && !before.tailObserved && before.submittedTails == 1 && tail->GetCompletedValue() == 0 &&
        state.actual.cache.queue().telemetry().exclusiveReads == 0 && !job.stats().readbacksVerified,
        "source COMPUTE already completed but actual derived-output DIRECT tail remains blocked");
    NativeCopyTextureTicket oldPublicTicket; NativeCopyTextureView oldPublicView;
    need(state.actual.cache.view(source.resource,source.revision,oldPublicTicket,oldPublicView) == S_OK,"completed source N still belongs to public publication before replacement");
    const auto retiredBefore = state.actual.cache.queue().telemetry().retiredVersions;
    (void)publicTexture(state,source.resource,true); NativeCopyTextureView reclaimed;
    need(state.actual.cache.queue().ready(oldPublicTicket,reclaimed) == E_INVALIDARG && state.actual.cache.queue().telemetry().retiredVersions > retiredBefore,
        "public source N is actually reclaimed while derived output DIRECT work remains gated");
    need(state.actual.cache.queue().telemetry().sourcePins == 0 && state.actual.cache.queue().telemetry().exclusiveReads == 0,
        "public source publication can advance independently while derived output remains actually in flight");
    auto* renderer = job.renderer(); auto* request = job.request();
    for (unsigned n = 0; n < 3; ++n) need(job.closeNonBlocking() == S_FALSE,"derived output retains entire Job until actual owned DIRECT point");
    need(job.renderer() == renderer && job.request() == request && job.finalizedTextures() == owner && owner->telemetry().stream.finalizer.outputBytes >= before.stream.finalizer.outputBytes,
        "pending output close preserves renderer/request/session and physical output charge");
    state.actual.fixture.releaseConsumer(); need(state.actual.fixture.drain() && waitFence(tail.Get(),1),"actual derived raster and owned DIRECT tail complete after gate release"); closeJob(job);
    need(job.result() == NativeOnceResult::Failed && !job.stats().readbacksVerified && !state.producer->telemetry().borrowedSession,
        "cancelled real raster returns producer session without manufacturing verified success");
    return "{\"name\":\"source_released_output_direct_retained\",\"completed\":true,\"blocked_close_i32\":[1,1,1],\"source_compute_completed\":true,\"public_source_can_advance\":true,\"old_public_source_reclaimed\":true,\"tail_before_release\":0,\"tail_after_release\":1,\"all_output_owners_retained\":true,\"no_fake_verified_success\":true}";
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
#ifndef FIREDODO_PUBLISHED_COPY_ONCE_ENTRY
#define FIREDODO_PUBLISHED_COPY_ONCE_ENTRY main
#endif
int FIREDODO_PUBLISHED_COPY_ONCE_ENTRY(int argc, char** argv)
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
                ensureProducer(state);
                const std::array<std::string,6> families{{sourceOrdering(state),onceParity(state),admissionGuards(state),cancellationGuards(state),sequentialSessions(state),closeDirect(state)}};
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
    const auto report = "{\"schema\":\"firedodo-native-published-copy-once-gpu-v1\",\"status\":"+quote(status)+",\"adapter\":"+quote(adapter)+",\"checks\":"+std::to_string(checks)+
        ",\"gpu_validation\":"+(gbv ? "true" : "false")+",\"failure\":"+quote(failure)+",\"process_id\":"+std::to_string(GetCurrentProcessId())+
        ",\"viewer_contact\":false,\"normal_viewer_activation\":false,\"public_inbox_consumer\":\"legacy_COPY_cache_only\",\"intentional_private_extra_copy\":false,\"published_source_mode\":true,\"private_source_copy_submissions\":0,\"direct_domain\":\"per_Once_session_owned_actual_tail\",\"direct_job_harness_not_bridge_owner_gate\":true,\"lighting_requested\":false,\"parity_scope\":\"POT_endpoints_f64_area_RGBA32F_fullchain_and_base_controls\""+data.str()+"}\n";
    try { writeNew(output,report); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } std::cout << report; return code;
}
