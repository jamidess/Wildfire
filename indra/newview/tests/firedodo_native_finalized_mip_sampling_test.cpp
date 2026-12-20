// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual implicit lower-mip raster sampling through the retained Once path.
// Captured Linear source/cache identity stays immutable; draw policy is local.
// Public COPY remains sole inbox consumer; the private extra COPY is intentional.
#define FIREDODO_GEOMETRY_COPY_TEST_HOOKS
#define main firedodo_mip_sampling_reference_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main
#include "../firedodo_native_retained_once_renderer.h"
#include "../firedodo_native_finalized_once_textures.h"
#include <cmath>

namespace
{
constexpr std::uint64_t epoch = 73, ownerId = 991;
constexpr unsigned expectedRasterRecords = 13, expectedClearWarnings = expectedRasterRecords*3;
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
    SkyTextureSnapshot frozenSource, nextSource;
    RetainedGrassOnceJob* frozenJob = nullptr;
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
    NativeFinalizedOnceTextureConfig config; config.samplingPolicy = policy; config.maxSourceBytes = 4096;
    config.maxOutputBytes = 8*65536; config.copyUploadBytes = 32768; config.copyDestinationBytes = 4*65536; config.maxSources = 2; return config;
}
RetainedGrassOnceJob& accept(OnceState& state, RetainedOnceKey id, const SkyTextureSnapshot& texture,
    NativeFinalizedSamplingPolicy policy, bool magnified = false)
{
    auto owned = std::make_unique<RetainedGrassOnceJob>(); auto& job = *owned; state.jobs.push_back(std::move(owned));
    auto config = configuration(policy); const auto source = scene(texture,id.requestId,magnified); const auto view = camera();
    const auto hash = skyTextureContentRevision(texture);
    need(job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,
        id,40,41,160,1,source,view,nullptr,nullptr,true,&config) == S_OK,"actual Once accepts explicit finalized sampling policy without lighting");
    config.samplingPolicy = policy == NativeFinalizedSamplingPolicy::GeneratedTrilinear ? NativeFinalizedSamplingPolicy::PreserveCaptured : NativeFinalizedSamplingPolicy::GeneratedTrilinear;
    need(job.finalizedTextures() && job.finalizedTextures()->telemetry().samplingPolicy == policy && job.stats().textureSamplingPolicy == policy,
        "owner copies policy at accept; later caller config mutation cannot change prepared draw");
    need(job.request() && job.request()->source() && skyTextureContentRevision(job.request()->source()->textures()[0]) == hash &&
        skyTextureContentRevision(texture) == hash && !job.request()->texturesForAdoption()->created() && state.actual.cache.queue().telemetry().consumerHolds == 0,
        "sampling policy preserves exact captured source hash and releases unused early public COPY leases"); return job;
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
void samplers(RetainedGrassOnceJob& job, const SkyTextureSnapshot& source, NativeFinalizedSamplingPolicy policy)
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
    const auto stats = job.finalizedTextures()->telemetry();
    need(stats.tailObserved && stats.submittedTails == 1 && stats.unusedTails == 0 && stats.stream.finalizer.copy.copySubmissions == 1 &&
        stats.stream.finalizer.baseDispatches == 1 && stats.stream.finalizer.mipDispatches == 5,
        "one actual owned DIRECT tail retires the complete private six-level chain");
}
void different(const CloudReadback* a, const CloudReadback* b, const char* message)
{ bool same = true; need(a && b && a->comparePixelBits(*b,true,same) == S_OK && !same,message); }

std::string simpleSampling(OnceState& state)
{
    const auto source = publicTexture(state); const auto hash = skyTextureContentRevision(source);
    const auto baseId = key(701); auto& base = accept(state,baseId,source,NativeFinalizedSamplingPolicy::PreserveCaptured); waitJob(state,base,baseId); samplers(base,source,NativeFinalizedSamplingPolicy::PreserveCaptured);
    const auto id = key(702); auto& job = accept(state,id,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear); waitJob(state,job,id); samplers(job,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear);
    const auto reference = control(state,cpuReference(source),id); compare(state,job,reference);
    different(job.readback(0),base.readback(0),"actual implicit lower-mip sampling differs from actual same-source MaxLOD0 Once");
    const auto level1 = control(state,cpuReference(source,1,false),id), level2 = control(state,cpuReference(source,2,false),id);
    different(job.readback(0),&state.actual.images[level1][0],"fractional trilinear image differs from isolated bilinear mip1");
    different(job.readback(0),&state.actual.images[level2][0],"fractional trilinear image differs from isolated bilinear mip2");
    need(skyTextureContentRevision(source) == hash && source.filter == SkyTextureFilter::Linear && source.mips.size() == 1,
        "base and generated draw policies share unchanged original CPU source identity");
    closeJob(base); closeJob(job);
    const auto magnifiedId = key(703); auto& magnified = accept(state,magnifiedId,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear,true); waitJob(state,magnified,magnifiedId); samplers(magnified,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear);
    const auto magnifiedControl = control(state,cpuReference(source,0,false),magnifiedId,true); compare(state,magnified,magnifiedControl); closeJob(magnified);
    return "{\"name\":\"simple_fractional_trilinear_and_magnification\",\"completed\":true,\"all_pixel_bits_equal\":true,\"planes\":4,\"pixels_per_plane\":256,\"generated_levels\":6,\"raw_max_lod\":0,\"draw_max_lod\":5,\"active_depth\":144,\"clear_pixels\":112,\"footprint\":3,\"differs_actual_base_once\":true,\"differs_rebased_mip1\":true,\"differs_rebased_mip2\":true,\"magnified_footprint\":0.25,\"magnified_matches_cpu_base\":true,\"source_hash_unchanged\":true,\"caller_config_mutation_ignored\":true}";
}
std::string grassSampling(OnceState& state)
{
    const auto source = publicTexture(state); const auto baseId = key(710,NativeOnceKind::Grass);
    // Finish the actual base-only Once BEFORE publishing N+1. This direct Job
    // harness does not emulate or claim the bridge's one-active-owner gate.
    auto& base = accept(state,baseId,source,NativeFinalizedSamplingPolicy::PreserveCaptured); waitJob(state,base,baseId); samplers(base,source,NativeFinalizedSamplingPolicy::PreserveCaptured);
    const auto id = key(711,NativeOnceKind::Grass); auto& job = accept(state,id,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear); auto gate = geometryGate(state,job);
    need(poll(state,job,id,42) == NativeOnceResult::Pending && !job.stats().gbufferSubmitted,"captured N geometry is genuinely held before raster");
    const auto first = job.finalizedTextures()->telemetry(); need(poll(state,job,id,42) == NativeOnceResult::Pending,"same-frame poll remains pending");
    const auto repeated = job.finalizedTextures()->telemetry();
    need(first.admissionPumps == repeated.admissionPumps && first.stream.finalizer.copy.copySubmissions == repeated.stream.finalizer.copy.copySubmissions &&
        first.stream.finalizer.postSubmissions == repeated.stream.finalizer.postSubmissions,"same-frame generated-sampling polls admit no extra producer work");
    // Queue a different revision while the exact frozen N is privately owned.
    state.nextSource = publicTexture(state,source.resource,true); state.frozenSource = source;
    need(state.nextSource.revision > source.revision && job.request()->source()->textures()[0].revision == source.revision &&
        skyTextureContentRevision(job.request()->source()->textures()[0]) == skyTextureContentRevision(source),"public cache truly publishes N+1 without recapturing frozen Once N");
    ok(gate->Signal(1),"release exact N geometry COPY"); waitJob(state,job,id,43); samplers(job,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear);
    const auto reference = control(state,cpuReference(source),id); compare(state,job,reference);
    different(job.readback(0),base.readback(0),"actual Grass RGB samples lower levels even while alpha1 coverage stays fixed");
    bool sameDepth = false; need(job.readback(3)->comparePixelBits(*base.readback(3),true,sameDepth) == S_OK && sameDepth,
        "opaque-alpha1 Grass preserves exact144-pixel depth coverage; this is not alpha-coverage correction qualification");
    state.frozenJob = &job; closeJob(base);
    return "{\"name\":\"grass_constant_alpha_frozen_n\",\"completed\":true,\"all_pixel_bits_equal\":true,\"planes\":4,\"pixels_per_plane\":256,\"active_depth\":144,\"clear_pixels\":112,\"alpha_source\":1,\"alpha_coverage_correction_qualified\":false,\"differs_actual_base_once\":true,\"depth_matches_base\":true,\"same_frame_admission_cap\":true,\"public_n1_published_while_geometry_held\":true,\"frozen_original_revision\":true}";
}
std::string freshNext(OnceState& state)
{
    need(state.frozenJob && state.frozenJob->result() == NativeOnceResult::Submitted,"frozen N has verified retired image before fresh N+1 Job");
    const auto id = key(712,NativeOnceKind::Grass); auto& job = accept(state,id,state.nextSource,NativeFinalizedSamplingPolicy::GeneratedTrilinear); waitJob(state,job,id); samplers(job,state.nextSource,NativeFinalizedSamplingPolicy::GeneratedTrilinear);
    const auto reference = control(state,cpuReference(state.nextSource),id); compare(state,job,reference);
    different(job.readback(0),state.frozenJob->readback(0),"fresh N+1 actual lower-mip raster changes pixels while old N reference remained exact");
    closeJob(job); closeJob(*state.frozenJob); state.frozenJob = nullptr;
    return "{\"name\":\"fresh_n1_after_frozen_original\",\"completed\":true,\"all_pixel_bits_equal\":true,\"planes\":4,\"pixels_per_plane\":256,\"active_depth\":144,\"new_revision_matches_cpu_chain\":true,\"new_revision_changes_pixels\":true,\"old_revision_retained_exact\":true}";
}
std::string policyGuards(OnceState& state)
{
    const auto source = publicTexture(state); const auto id = key(720); const auto view = camera();
    for (unsigned kind = 0; kind < 3; ++kind)
    {
        auto input = source; auto config = configuration(NativeFinalizedSamplingPolicy::GeneratedTrilinear); bool generate = true;
        if (kind == 0) config.samplingPolicy = static_cast<NativeFinalizedSamplingPolicy>(2);
        if (kind == 1) { input.resource = ViewerTextureInbox::allocateResourceToken(); input.revision = 1; input.filter = SkyTextureFilter::Point; }
        if (kind == 2) generate = false;
        const auto packet = scene(input,id.requestId+kind); auto owned = std::make_unique<RetainedGrassOnceJob>(); auto& job = *owned; state.jobs.push_back(std::move(owned));
        const auto before = state.actual.cache.queue().telemetry();
        need(job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,
            key(id.requestId+kind),40,41,160,1,packet,view,nullptr,nullptr,generate,&config) == E_INVALIDARG && !job.created() && !job.request() && !job.finalizedTextures() &&
            job.stats().failureRecorded && !job.stats().rasterSubmitAttempted,"invalid policy, unsupported Point or sampling without generation rejects before Job ownership/admission");
        const auto after = state.actual.cache.queue().telemetry();
        need(before.copySubmissions == after.copySubmissions && before.consumerHolds == after.consumerHolds,
            "rejected policy never consumes or holds a public COPY resource");
        if (kind < 2)
        {
            NativeFinalizedOnceTextures owner;
            need(owner.create(state.actual.fixture.device(),state.actual.fixture.direct(),epoch,{input},config) == E_INVALIDARG && !owner.created() && owner.closeNonBlocking() == S_OK,
                "component also rejects bad policy or Point before State allocation/private GPU admission");
        }
        closeJob(job);
    }
    return "{\"name\":\"policy_and_source_identity_guards\",\"completed\":true,\"invalid_enum_rejected\":true,\"point_unsupported\":true,\"sampling_without_generation_rejected\":true,\"rejected_before_ownership_and_admission\":true,\"source_identity_not_rewritten\":true}";
}
std::string cancelPost(OnceState& state)
{
    const auto source = publicTexture(state); const auto id = key(730); auto& job = accept(state,id,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear);
    auto geometry = geometryGate(state,job); auto post = postGate(state,job); std::uint64_t frame = 42; const auto start = GetTickCount64();
    while (!job.finalizedTextures()->telemetry().stream.finalizer.postSubmissions)
    {
        if (poll(state,job,id,frame++) != NativeOnceResult::Pending || frame >= 160 || GetTickCount64()-start >= 5000) throw std::runtime_error("blocked generated mip post timeout"); Sleep(1);
    }
    auto* owner = job.finalizedTextures(); const auto before = owner->telemetry(); Com<ID3D12Fence> tail = owner->directFenceForTesting();
    for (unsigned n = 0; n < 3; ++n) need(job.closeNonBlocking() == S_FALSE,"repeated cancelled close retains actually blocked post output and geometry");
    const auto held = owner->telemetry();
    need(!job.stats().gbufferSubmitted && held.unusedTails == 1 && held.submittedTails == 0 && held.stream.finalizer.outputBytes > 0 &&
        held.stream.finalizer.outputBytes == before.stream.finalizer.outputBytes && waitFence(tail.Get(),1),"completed unused DIRECT tail cannot release unfinished COMPUTE output");
    ok(post->Signal(1),"release cancelled post gate"); ok(geometry->Signal(1),"release cancelled geometry gate"); closeJob(job);
    return "{\"name\":\"cancel_pending_generated_post\",\"completed\":true,\"raster_submitted\":false,\"blocked_close_i32\":[1,1,1],\"unused_tails\":1,\"post_allocation_retained\":true,\"safe_close_after_actual_release\":true}";
}
std::string closeDirect(OnceState& state)
{
    const auto source = publicTexture(state); const auto id = key(740); auto& job = accept(state,id,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear);
    state.actual.fixture.blockConsumer(2); std::uint64_t frame = 42; const auto start = GetTickCount64();
    while (!job.stats().gbufferSubmitted)
    {
        if (poll(state,job,id,frame++) != NativeOnceResult::Pending || frame >= 160 || GetTickCount64()-start >= 45000) throw std::runtime_error("blocked generated sampling raster timeout"); Sleep(1);
    }
    ++state.rasterRecords; auto* owner = job.finalizedTextures(); const auto before = owner->telemetry(); Com<ID3D12Fence> tail = owner->directFenceForTesting();
    need(before.tailIssued && !before.tailObserved && before.submittedTails == 1 && before.unusedTails == 0 && tail->GetCompletedValue() == 0 && !job.stats().readbacksVerified,
        "actual raster Execute cannot pass independent DIRECT gate or falsely complete owned tail");
    auto* renderer = job.renderer(); auto* request = job.request();
    for (unsigned n = 0; n < 3; ++n) need(job.closeNonBlocking() == S_FALSE,"repeated close retains real pending generated-sampling raster");
    need(job.renderer() == renderer && job.request() == request && job.finalizedTextures() == owner &&
        owner->telemetry().stream.finalizer.outputBytes == before.stream.finalizer.outputBytes,"all draw/session/source owners retained until actual owned DIRECT completion");
    state.actual.fixture.releaseConsumer(); need(state.actual.fixture.drain() && waitFence(tail.Get(),1),"actual raster and owned DIRECT tail complete after gate release");
    closeJob(job); need(job.result() == NativeOnceResult::Failed && !job.stats().readbacksVerified,"cancelled submitted work never fabricates verified success");
    return "{\"name\":\"close_pending_actual_owned_direct\",\"completed\":true,\"blocked_close_i32\":[1,1,1],\"submitted_tails\":1,\"unused_tails\":0,\"tail_before_release\":0,\"tail_after_release\":1,\"all_owners_retained\":true,\"no_fake_verified_success\":true}";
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
                const std::array<std::string,6> families{{simpleSampling(state),grassSampling(state),freshNext(state),policyGuards(state),cancelPost(state),closeDirect(state)}};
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
    const auto report = "{\"schema\":\"firedodo-native-finalized-mip-sampling-gpu-v1\",\"status\":"+quote(status)+",\"adapter\":"+quote(adapter)+",\"checks\":"+std::to_string(checks)+
        ",\"gpu_validation\":"+(gbv ? "true" : "false")+",\"failure\":"+quote(failure)+",\"process_id\":"+std::to_string(GetCurrentProcessId())+
        ",\"viewer_contact\":false,\"normal_viewer_activation\":false,\"public_inbox_consumer\":\"legacy_COPY_cache_only\",\"intentional_private_extra_copy\":true,\"direct_domain\":\"per_Once_session_owned_actual_tail\",\"direct_job_harness_not_bridge_owner_gate\":true,\"lighting_requested\":false,\"parity_scope\":\"POT_endpoints_f64_area_RGBA32F_fullchain_and_rebased_controls\""+data.str()+"}\n";
    try { writeNew(output,report); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } std::cout << report; return code;
}
