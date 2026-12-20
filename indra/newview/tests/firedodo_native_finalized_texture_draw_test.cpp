// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual prepared finalized textures -> Grass/Simple MRT and depth draws.
// The test owns ONE explicit shared DIRECT scalar domain on Fixture::direct.
// Renderer-private fences are never supplied to stream.acquire/retire.
#define main firedodo_finalized_draw_reference_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main
#include "../firedodo_native_finalized_texture_bindings.h"
#include <cmath>
#include <iomanip>

namespace
{
constexpr std::uint64_t drawEpoch = 9401;
constexpr unsigned expectedRecordings = 9, expectedClearWarnings = expectedRecordings*3;
struct DrawItem
{
    std::unique_ptr<GrassRenderer> renderer;
    GrassSnapshot source;
    std::array<CloudReadback,4> images;
    std::uint64_t reservation = 0;
    bool submitted = false;
};
struct DrawState
{
    Fixture fixture;
    ViewerTextureInbox inbox{ViewerTextureInboxLimits{4096,1024,16,32,16}};
    std::unique_ptr<NativeFinalizedTextureStream> stream;
    std::vector<std::unique_ptr<DrawItem>> draws;
    Com<ID3D12Fence> postGate, copyTail, postTail;
    UINT64 copyTailValue = 0, postTailValue = 0, reserved = 0, signaled = 0;
    unsigned records = 0;
    bool created = false;
    bool terminal() const noexcept
    {
        if (stream && FAILED(stream->failureReason())) return true;
        for (const auto& item : draws) if (item->renderer && item->renderer->poisoned()) return true;
        return false;
    }
    bool close() noexcept
    {
        if (!created) return true;
        if (!stream || terminal()) return false;
        if ((postGate && FAILED(postGate->Signal(1))) || !fixture.releaseGateNoThrow()) return false;
        // Fulfill the caller's entire ordered reservation domain only AFTER
        // every possible renderer Execute; abandoned packets have no Execute.
        if (reserved > signaled)
        {
            if (FAILED(fixture.direct()->Signal(fixture.consumerFence(),reserved))) return false;
            signaled = reserved;
        }
        if (!waitFence(fixture.consumerFence(),reserved) || !fixture.drain()) return false;
        for (const auto& item : draws)
            if (item->submitted && item->renderer->ready() != S_OK) return false;
        auto* copy = stream->copyQueue(); auto* post = stream->postQueue();
        if (copy && (FAILED(copy->Signal(copyTail.Get(),++copyTailValue)) || !waitFence(copyTail.Get(),copyTailValue))) return false;
        if (post && (FAILED(post->Signal(postTail.Get(),++postTailValue)) || !waitFence(postTail.Get(),postTailValue))) return false;
        const auto actual = fixture.consumerFence()->GetCompletedValue();
        if (actual == UINT64_MAX || FAILED(stream->retire(actual))) return false;
        const auto start = GetTickCount64();
        for (;;)
        {
            const HRESULT hr = stream->closeNonBlocking();
            if (hr == S_OK) { created = false; draws.clear(); stream.reset(); return true; }
            if (FAILED(hr) || GetTickCount64()-start >= 5000) return false;
            Sleep(1);
        }
    }
};
class DrawOwner
{
    std::unique_ptr<DrawState> state = std::make_unique<DrawState>();
public:
    DrawState& get() { return *state; }
    void quarantine() noexcept { (void)state.release(); }
    ~DrawOwner() { if (state && !state->close()) (void)state.release(); }
};
void start(DrawState& state)
{
    need(!state.created,"prior dedicated draw stream explicitly closed");
    state.inbox.configure(false,drawEpoch); state.inbox.configure(true,drawEpoch);
    ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.postGate)),"fresh independent post gate");
    ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.copyTail)),"fresh actual COPY test tail");
    ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.postTail)),"fresh actual COMPUTE test tail");
    state.copyTailValue = state.postTailValue = 0;
    NativeFinalizedTextureStreamConfig config; config.maxEntries = 2; config.cpuBytes = 4096;
    config.finalizer.sourceCopy.slotCount = 2; config.finalizer.sourceCopy.uploadBytes = 8192;
    config.finalizer.sourceCopy.destinationBytes = 4*65536; config.finalizer.sourceCopy.maxVersions = 4;
    config.finalizer.maxJobs = 2; config.finalizer.maxLiveOutputs = 4; config.finalizer.maxOutputBytes = 8*65536;
    config.cacheBudget.maxEntries = 2; config.cacheBudget.maxResidentBytes = 8*65536; config.cacheBudget.maxStagingBytes = 4096;
    state.stream = std::make_unique<NativeFinalizedTextureStream>();
    need(state.stream->create(state.fixture.device(),drawEpoch,state.inbox,config) == S_OK,"create opt-in dedicated stream and internal typed cache");
    state.created = true; need(state.stream->pump(1,0,0,0) == S_OK,"consume initial reset without producer work");
}
SkyTextureSnapshot offer(DrawState& state, std::uint64_t resource, unsigned variant = 0)
{
    SkyTextureSnapshot source; source.resource = resource; source.format = SkyTextureFormat::LinearRGBA8;
    source.filter = SkyTextureFilter::Linear; source.lastMip = 0;
    SkyTextureMip mip; mip.width = mip.height = 2;
    mip.bytes = std::vector<std::uint8_t>{0,0,255,0, 255,0,0,255, 0,255,0,0, 255,255,0,255};
    if (variant) for (auto& value : mip.bytes) value = static_cast<std::uint8_t>(255-value);
    source.mips.push_back(std::move(mip));
    std::vector<std::uint8_t> raw(source.mips[0].bytes.data(),source.mips[0].bytes.data()+16);
    auto prepared = state.inbox.prepareRaw(resource,raw.data(),raw.size(),2,2,4);
    need(bool(prepared),"prepare real immutable endpoint RGBA8 inbox payload"); source.revision = prepared.revision();
    std::fill(raw.begin(),raw.end(),std::uint8_t{0}); need(state.inbox.publish(std::move(prepared)),"publish copied payload after original buffer mutation"); return source;
}
SkyTextureSnapshot cpuFloat(const SkyTextureSnapshot& source)
{
    SkyTextureSnapshot result = source; result.format = SkyTextureFormat::LinearRGBA32F;
    result.mips.clear(); SkyTextureMip mip; mip.width = mip.height = 2; mip.bytes.resize(16*sizeof(float));
    bool endpoints = true;
    for (std::size_t index = 0; index < 16; ++index)
    {
        const auto byte = source.mips[0].bytes[index]; const float value = static_cast<float>(byte)/255.f;
        endpoints = endpoints && (byte == 0 || byte == 255) && (value == 0.f || value == 1.f);
        std::memcpy(mip.bytes.data()+index*sizeof(float),&value,sizeof(float));
    }
    result.mips.push_back(std::move(mip));
    need(endpoints && result.validate() == SkyTextureCheck::Ready,"independent CPU endpoint conversion is exactly representable float0/1"); return result;
}
GrassSnapshot packet(const SkyTextureSnapshot& texture, std::uint64_t frame = 1, std::uint64_t epoch = drawEpoch)
{
    std::array<GrassVertex,4> vertices{};
    vertices[0].position = {-1,-1,.5f}; vertices[0].uv = {-.25f,1.25f};
    vertices[1].position = {-1,1,.5f}; vertices[1].uv = {-.25f,-.25f};
    vertices[2].position = {1,-1,.5f}; vertices[2].uv = {1.25f,1.25f};
    vertices[3].position = {1,1,.5f}; vertices[3].uv = {1.25f,-.25f};
    for (auto& vertex : vertices) { vertex.normal = {0,0,1}; vertex.color = {128,255,64,255}; }
    const std::array<std::uint32_t,6> indices{0,2,1,2,3,1}; GrassDrawSource draw;
    draw.resource = 91; draw.revision = texture.revision; draw.vertices = vertices.data(); draw.vertexCount = vertices.size();
    draw.indices = indices.data(); draw.indexCount = indices.size(); draw.texture = &texture;
    GrassSnapshot result; need(result.capture({frame,epoch,91,texture.revision},&draw,1) == GrassCheck::Ready,"capture exact frame/epoch/source identity for shared quad"); return result;
}
void waitCandidate(DrawState& state)
{
    const auto start = GetTickCount64();
    while (!state.stream->telemetry().completedUnpublished)
    {
        if (FAILED(state.stream->pump(2,1,1,8192)) || GetTickCount64()-start >= 5000) throw std::runtime_error("finalized draw candidate timeout");
        Sleep(1);
    }
    need(state.stream->telemetry().completedUnpublished > 0,"whole real COMPUTE chain completed before descriptor preparation");
}
NativeFinalizedTextureBindings prepare(DrawState& state, const SkyTextureSnapshot& source)
{
    NativeFinalizedTextureBindings bindings; const auto reservation = ++state.reserved;
    need(bindings.create(*state.stream,state.fixture.direct(),drawEpoch,reservation,{source}) == S_OK,"prepare exact physical finalized lease under actual caller reservation");
    NativeCachedTextureLease lease;
    need(bindings.textureView(0,lease) == S_OK && lease.valid() && lease.version == source.revision &&
        lease.srv.Format == DXGI_FORMAT_R32G32B32A32_FLOAT && lease.srv.Texture2D.MipLevels == 2 &&
        lease.sampler.Filter == D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT && lease.sampler.MaxLOD == 0 && !lease.pendingUpload,
        "prepared float full-SRV descriptor preserves base-only Linear interpretation"); return bindings;
}
DrawItem& createDraw(DrawState& state, const SkyTextureSnapshot& source, TexturedMeshMode mode,
    NativeFinalizedTextureBindings* bindings = nullptr)
{
    auto item = std::make_unique<DrawItem>(); item->renderer = std::make_unique<GrassRenderer>(); item->source = packet(source);
    item->reservation = bindings ? bindings->reservation() : 0;
    state.draws.push_back(std::move(item)); auto& out = *state.draws.back();
    TerrainPipelineConfig config; config.layout = CloudTargetLayout::FloatDiagnostic; std::string diagnostics;
    const HRESULT hr = out.renderer->create(state.fixture.device(),state.fixture.direct(),config,out.source,&diagnostics,mode,nullptr,nullptr,nullptr,bindings);
    if (FAILED(hr)) throw std::runtime_error("actual finalized/control renderer create: "+diagnostics);
    need(hr == S_OK && out.renderer->usesFinalizedTextures() == (out.reservation != 0) && out.renderer->copyCache() == nullptr,
        "explicit finalized branch or independent CPU-float control selected without COPY fallback");
    if (out.reservation) need(out.renderer->finalizedReservation() == out.reservation && !bindings->created(),"exact prepared descriptor packet adopted once");
    return out;
}
void record(DrawState& state, DrawItem& item)
{
    const auto view = camera(); need(item.renderer->record(item.source,view) == S_OK,"record actual Grass/Simple textured draw"); ++state.records;
    for (unsigned plane = 0; plane < 4; ++plane)
    {
        auto* output = plane == 3 ? item.renderer->depthOutput() : item.renderer->output(plane);
        ok(item.images[plane].create(state.fixture.device(),output,view.width,view.height),"create whole-plane draw readback");
        ok(item.images[plane].record(item.renderer->readbackCommands(),output),"record independent whole-plane draw readback");
    }
}
void submit(DrawState& state, DrawItem& item)
{
    state.fixture.markExternalExecutionPossible(); need(item.renderer->submit() == S_OK,"actual renderer DIRECT Execute and private fence signal"); item.submitted = true;
    if (item.reservation)
    {
        need(item.reservation > state.signaled,"caller signals prepared reservations in submission order");
        ok(state.fixture.direct()->Signal(state.fixture.consumerFence(),item.reservation),"actual shared caller-domain signal AFTER renderer submit on same DIRECT queue");
        state.signaled = item.reservation;
    }
}
void observe(DrawState& state)
{
    need(waitFence(state.fixture.consumerFence(),state.signaled) && state.fixture.drain(),"actual shared DIRECT tail completes before stream retirement/readback");
    for (const auto& item : state.draws) if (item->submitted) need(item->renderer->ready() == S_OK,"actual renderer private fence also ready");
    const auto actual = state.fixture.consumerFence()->GetCompletedValue();
    need(actual != UINT64_MAX && state.stream->retire(actual) == S_OK,"retire stream using observed explicit caller fence, never renderer-private scalar");
}
std::uint64_t comparePair(DrawItem& actual, DrawItem& control, TexturedMeshMode mode)
{
    for (unsigned plane = 0; plane < 4; ++plane)
    {
        bool exact = false; need(actual.images[plane].comparePixelBits(control.images[plane],true,exact) == S_OK && exact,
            "all pixel bits match independent same-format CPU float control for each MRT and D32");
    }
    CloudReadbackStats diffuse, normal, depth; CloudReadbackAlphaStats normalAlpha; CloudReadbackDepthStats coverage;
    need(actual.images[0].inspect(diffuse) == S_OK && actual.images[2].inspect(normal,&normalAlpha) == S_OK &&
        actual.images[3].inspect(depth,nullptr,&coverage) == S_OK,"inspect actual finite image and depth coverage");
    const bool mask = mode == TexturedMeshMode::GrassMask;
    need(diffuse.finite && normal.finite && depth.finite && diffuse.pixels == 256 && depth.pixels == 256 &&
        diffuse.nonzeroPixels == coverage.activePixels && normalAlpha.materialPixels == coverage.activePixels &&
        normalAlpha.zeroPixels == 256-coverage.activePixels &&
        (mask ? coverage.activePixels > 0 && coverage.activePixels < 256 : coverage.activePixels == 256),
        "real sampled image has visible material and expected masked/opaque coverage plus clear pixels"); return coverage.activePixels;
}
std::string pendingFamily(DrawState& state)
{
    start(state); const auto resource = ViewerTextureInbox::allocateResourceToken();
    ok(state.stream->postQueue()->Wait(state.postGate.Get(),1),"external gate blocks real post work"); const auto source = offer(state,resource);
    NativeFinalizedTextureBindings missing;
    need(missing.create(*state.stream,state.fixture.direct(),drawEpoch,++state.reserved,{source}) == E_PENDING && !missing.created(),"CPU event alone cannot prepare finalized draw descriptors");
    const auto start = GetTickCount64();
    while (!state.stream->telemetry().finalizer.postSubmissions)
    { if (FAILED(state.stream->pump(2,1,1,8192)) || GetTickCount64()-start >= 5000) throw std::runtime_error("blocked draw post timeout"); Sleep(1); }
    NativeFinalizedTextureBindings blocked;
    need(blocked.create(*state.stream,state.fixture.direct(),drawEpoch,++state.reserved,{source}) == E_PENDING && !blocked.created(),"COPY done but blocked COMPUTE cannot prepare partial mip chain");
    ok(state.postGate->Signal(1),"release only external post test gate"); waitCandidate(state); auto initial = prepare(state,source);
    const auto newer = offer(state,resource,1); NativeFinalizedTextureBindings mismatch;
    need(mismatch.create(*state.stream,state.fixture.direct(),drawEpoch,++state.reserved,{newer}) == E_PENDING && !mismatch.created() &&
        state.stream->lookup(resource,drawEpoch).publishedRevision == source.revision,"fallback N cannot masquerade as exact requested N+1 prepared draw");
    initial = NativeFinalizedTextureBindings{}; // Packet wrapper dies before its stream owner.
    need(state.close(),"pending preparation closes after caller fulfills all attempted reservations");
    return "{\"name\":\"pending_and_revision_fallback\",\"completed\":true,\"before_copy_i32\":-2147483638,\"post_pending_i32\":-2147483638,\"wrong_revision_i32\":-2147483638}";
}
std::string parityFamily(DrawState& state, TexturedMeshMode mode)
{
    start(state); const auto source = offer(state,ViewerTextureInbox::allocateResourceToken()); waitCandidate(state); auto bindings = prepare(state,source);
    auto& actual = createDraw(state,source,mode,&bindings); auto& control = createDraw(state,cpuFloat(source),mode);
    record(state,actual); record(state,control); submit(state,actual); submit(state,control); observe(state);
    const auto active = comparePair(actual,control,mode);
    need(actual.renderer->record(actual.source,camera()) == E_UNEXPECTED,"finalized single-use renderer cannot record a second frame");
    const auto changed = packet(source,2);
    need(actual.renderer->record(changed,camera()) == E_UNEXPECTED,"single-use branch cannot silently rebuild changed source through CPU fallback");
    need(state.close(),"same-format pixel parity family closes after actual caller retirement");
    return std::string("{\"name\":\"")+(mode == TexturedMeshMode::GrassMask ? "grass_mrt_depth_parity" : "simple_mrt_depth_parity")+
        "\",\"completed\":true,\"pixel_bits_equal\":true,\"planes\":4,\"pixels_per_plane\":256,\"active_depth\":"+std::to_string(active)+
        ",\"generated_srv_levels\":2,\"sampler_max_lod\":0,\"cpu_control\":\"independent_RGBA32F_endpoint_base\"}";
}
std::string frozenAndClose(DrawState& state)
{
    start(state); const auto resource = ViewerTextureInbox::allocateResourceToken(); const auto first = offer(state,resource); waitCandidate(state);
    auto firstBindings = prepare(state,first); NativeCachedTextureLease firstView;
    need(firstBindings.textureView(0,firstView) == S_OK,"capture exact physical N before superseding publication");
    auto& actualN = createDraw(state,first,TexturedMeshMode::OpaqueSimple,&firstBindings);
    const auto next = offer(state,resource,1); waitCandidate(state); auto nextBindings = prepare(state,next); NativeCachedTextureLease newView;
    need(nextBindings.textureView(0,newView) == S_OK && newView.texture != firstView.texture &&
        state.stream->lookup(resource,drawEpoch).publishedRevision == next.revision,"publish independent physical N+1 before actual N draw");
    auto& actualN1 = createDraw(state,next,TexturedMeshMode::OpaqueSimple,&nextBindings);
    auto& controlN = createDraw(state,cpuFloat(first),TexturedMeshMode::OpaqueSimple);
    auto& controlN1 = createDraw(state,cpuFloat(next),TexturedMeshMode::OpaqueSimple);
    NativeCachedTextureLease frozen;
    need(actualN.renderer->finalizedTextureView(0,frozen) == S_OK && frozen.texture == firstView.texture && frozen.version == first.revision,
        "adopted N descriptors remain frozen after stream N+1 publication");
    record(state,actualN); record(state,actualN1); record(state,controlN); record(state,controlN1);
    state.fixture.blockConsumer(2); submit(state,actualN); submit(state,actualN1); submit(state,controlN); submit(state,controlN1);
    const auto held = state.stream->telemetry().finalizer;
    need(state.fixture.consumerFence()->GetCompletedValue() < actualN.reservation && held.liveOutputs == 2 && held.outputBytes > 0,
        "real blocked DIRECT use retains old and new finalized physical allocations");
    for (unsigned retry = 0; retry < 3; ++retry) need(state.stream->closeNonBlocking() == S_FALSE,"stream close cannot succeed before shared DIRECT reservations actually complete");
    state.fixture.releaseConsumer(); observe(state); const auto activeN = comparePair(actualN,controlN,TexturedMeshMode::OpaqueSimple);
    const auto activeN1 = comparePair(actualN1,controlN1,TexturedMeshMode::OpaqueSimple); bool sameImage = true;
    need(actualN.images[0].comparePixelBits(actualN1.images[0],true,sameImage) == S_OK && !sameImage,"fresh N+1 packet visibly changes actual sampled pixels");
    need(state.close(),"actual caller-domain retirement permits final stream close");
    return "{\"name\":\"frozen_n_n1_direct_close\",\"completed\":true,\"planes_per_pair\":4,\"pixels_per_plane\":256,\"both_pairs_pixel_bits_equal\":true,\"n1_changes_pixels\":true,\"frozen_n_pointer\":true,\"held_outputs\":"+
        std::to_string(held.liveOutputs)+",\"active_n\":"+std::to_string(activeN)+",\"active_n1\":"+std::to_string(activeN1)+",\"blocked_close_i32\":[1,1,1]}";
}
std::string guardFamily(DrawState& state)
{
    start(state); const auto source = offer(state,ViewerTextureInbox::allocateResourceToken()); waitCandidate(state); auto bindings = prepare(state,source);
    const auto original = packet(source); TerrainPipelineConfig config; config.layout = CloudTargetLayout::FloatDiagnostic;
    D3D12_COMMAND_QUEUE_DESC queueDesc{}; queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT; Com<ID3D12CommandQueue> otherQueue;
    ok(state.fixture.device()->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&otherQueue)),"second actual DIRECT queue on same device");
    GrassRenderer wrongQueue;
    need(!bindings.matchesConsumerQueue(otherQueue.Get()) && wrongQueue.create(state.fixture.device(),otherQueue.Get(),config,original,nullptr,
        TexturedMeshMode::OpaqueSimple,nullptr,nullptr,nullptr,&bindings) == E_INVALIDARG,"same device and queue kind do not authorize prepared descriptors on another queue");
    // D3D12CreateDevice is singleton per adapter. WARP supplies only a
    // genuinely different device identity; create no queue or work on it.
    Com<IDXGIFactory4> factory; Com<IDXGIAdapter> identityAdapter; Com<ID3D12Device> otherDevice;
    ok(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"distinct identity factory");
    ok(factory->EnumWarpAdapter(IID_PPV_ARGS(&identityAdapter)),"WARP adapter for identity-only negative guard");
    ok(D3D12CreateDevice(identityAdapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&otherDevice)),"distinct WARP device without GPU commands");
    Com<IUnknown> primaryIdentity, otherIdentity;
    ok(state.fixture.device()->QueryInterface(IID_PPV_ARGS(&primaryIdentity)),"canonical primary device identity");
    ok(otherDevice.As(&otherIdentity),"canonical negative device identity");
    const auto primaryLuid = state.fixture.device()->GetAdapterLuid(), otherLuid = otherDevice->GetAdapterLuid();
    need(primaryIdentity.Get() != otherIdentity.Get() &&
        (primaryLuid.LowPart != otherLuid.LowPart || primaryLuid.HighPart != otherLuid.HighPart),
        "negative device really has a different canonical identity and adapter LUID");
    GrassRenderer wrongDevice;
    need(!bindings.matchesDevice(otherDevice.Get()) && wrongDevice.create(otherDevice.Get(),state.fixture.direct(),config,original,nullptr,
        TexturedMeshMode::OpaqueSimple,nullptr,nullptr,nullptr,&bindings) == E_INVALIDARG,"prepared physical texture cannot be adopted by a different device identity");
    auto changedSource = source; changedSource.mips[0].bytes[0] ^= 255; const auto changedPacket = packet(changedSource); GrassRenderer wrongSource;
    need(!bindings.preparedFor(changedPacket.textures()) && wrongSource.create(state.fixture.device(),state.fixture.direct(),config,changedPacket,nullptr,
        TexturedMeshMode::OpaqueSimple,nullptr,nullptr,nullptr,&bindings) == E_INVALIDARG,"prepared source content mismatch rejects before CPU fallback or adoption");
    const auto wrongEpochPacket = packet(source,1,drawEpoch+1); GrassRenderer wrongEpoch;
    need(wrongEpoch.create(state.fixture.device(),state.fixture.direct(),config,wrongEpochPacket,nullptr,TexturedMeshMode::OpaqueSimple,
        nullptr,nullptr,nullptr,&bindings) == E_INVALIDARG,"packet epoch must match prepared finalized source epoch");
    auto& once = createDraw(state,source,TexturedMeshMode::OpaqueSimple,&bindings);
    need(once.renderer->record(packet(source,2),camera()) == E_INVALIDARG && once.renderer->record(once.source,camera()) == E_UNEXPECTED,
        "first invalid frame-identity attempt consumes finalized single-use guard before recording");
    need(state.close(),"guard-only prepared reservations fulfilled by actual caller queue tail");
    return "{\"name\":\"queue_device_source_single_use_guards\",\"completed\":true,\"wrong_queue\":true,\"wrong_device\":true,\"wrong_source\":true,\"wrong_epoch\":true,\"invalid_first_attempt_consumes_use\":true}";
}
std::string cancelledAndRevoked(DrawState& state)
{
    start(state); const auto source = offer(state,ViewerTextureInbox::allocateResourceToken()); waitCandidate(state);
    {
        auto abandoned = prepare(state,source);
        need(abandoned.created(),"unsubmitted prepared packet is valid before ordinary destruction");
    }
    const auto abandonedReservation = state.reserved;
    need(state.stream->telemetry().maxDirectReservation == abandonedReservation && state.stream->telemetry().completedDirectValue < abandonedReservation,
        "destroyed unsubmitted binder retains actual caller reservation obligation");
    auto bindings = prepare(state,source); auto& revoked = createDraw(state,source,TexturedMeshMode::GrassMask,&bindings); record(state,revoked);
    state.inbox.remove(source.resource);
    need(revoked.renderer->submit() == E_ABORT && !revoked.submitted && !state.stream->telemetry().poisoned,
        "logical removal after record rejects submit before Execute without terminal GPU poison");
    state.fixture.blockConsumer(3);
    ok(state.fixture.direct()->Signal(state.fixture.consumerFence(),state.reserved),"actual caller tail fulfills abandoned and revoked reservations on same ordered queue");
    state.signaled = state.reserved;
    need(state.stream->closeNonBlocking() == S_FALSE && state.fixture.consumerFence()->GetCompletedValue() < state.reserved,
        "destroy/withdraw cannot fake actual DIRECT completion to permit close");
    state.fixture.releaseConsumer(); observe(state); need(state.close(),"actual caller tail and observation safely close cancelled/withdrawn work");
    return "{\"name\":\"abandoned_and_record_then_remove\",\"completed\":true,\"abandoned_obligation_retained\":true,\"submit_rejected_before_execute\":true,\"unused_reservations_actual_tail\":true,\"close_waits_for_actual_direct\":true}";
}
void diagnostics(ID3D12InfoQueue* info, std::ostringstream& data)
{
    unsigned errors = 0, corruptions = 0, warnings = 0, unexpectedWarnings = 0;
    const auto discarded = info->GetNumMessagesDiscardedByMessageCountLimit(), count = info->GetNumStoredMessages();
    need(count <= 8192 && discarded == 0,"bounded complete raw diagnostics retained after cleanup");
    data << ",\"debug\":{\"discarded\":" << discarded << ",\"messages\":[";
    for (UINT64 index = 0; index < count; ++index)
    {
        SIZE_T bytes = 0;
        if (FAILED(info->GetMessage(index,nullptr,&bytes)) || bytes < sizeof(D3D12_MESSAGE) || bytes > 65536) throw std::runtime_error("invalid bounded diagnostic size");
        std::vector<std::uint8_t> storage(bytes); auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        if (FAILED(info->GetMessage(index,message,&bytes))) throw std::runtime_error("raw diagnostic read failed");
        if (index) data << ',';
        data << "{\"id\":" << static_cast<unsigned>(message->ID) << ",\"severity\":" << static_cast<unsigned>(message->Severity)
            << ",\"category\":" << static_cast<unsigned>(message->Category) << ",\"description\":" << quote(message->pDescription ? message->pDescription : "") << '}';
        errors += message->Severity == D3D12_MESSAGE_SEVERITY_ERROR; corruptions += message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION;
        if (message->Severity == D3D12_MESSAGE_SEVERITY_WARNING)
        {
            ++warnings;
            unexpectedWarnings += message->ID != D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE ||
                message->Category != D3D12_MESSAGE_CATEGORY_EXECUTION;
        }
    }
    data << "],\"errors\":" << errors << ",\"corruptions\":" << corruptions << ",\"warnings\":" << warnings
        << ",\"unexpected_warnings\":" << unexpectedWarnings << ",\"expected_id820_warnings\":" << expectedClearWarnings << '}';
    need(!errors && !corruptions && !unexpectedWarnings && warnings == expectedClearWarnings,
        "only exact predeclared record-count clear diagnostics820 accepted; no other GPU warnings/errors");
}
}
int main(int argc, char** argv)
{
    std::filesystem::path output; bool gbv = false;
    for (int n = 1; n < argc; ++n)
    { const std::string arg = argv[n]; if (arg == "--output" && n+1 < argc) output = std::filesystem::u8path(argv[++n]);
        else if (arg == "--gpu-validation") gbv = true; else return 2; }
    if (output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string adapter, failure, status = "FAIL"; int code = 1; std::ostringstream data;
    try
    {
        DrawOwner owner; auto& state = owner.get();
        if (!state.fixture.initialize(gbv,adapter)) { status = "NOT_RUN"; code = 77; failure = "Hardware/debug/validation unavailable"; }
        else
        {
            bool diagnosticsAttempted = false;
            try
            {
                const std::array<std::string,6> families{{pendingFamily(state),parityFamily(state,TexturedMeshMode::GrassMask),
                    parityFamily(state,TexturedMeshMode::OpaqueSimple),frozenAndClose(state),guardFamily(state),cancelledAndRevoked(state)}};
                data << ",\"families\":["; for (unsigned index = 0; index < families.size(); ++index) { if (index) data << ','; data << families[index]; } data << ']';
                need(state.records == expectedRecordings && state.close(),"exact planned draw inventory and cleanup completed before diagnostics");
                data << ",\"successful_recordings\":" << state.records << ",\"cleanup_complete\":true";
                diagnosticsAttempted = true; diagnostics(state.fixture.info(),data); status = "PASS"; code = 0;
            }
            catch (...)
            {
                const bool terminalBefore = state.terminal(); const bool cleaned = state.close();
                const bool terminal = terminalBefore || state.terminal();
                data << ",\"failure_cleanup_complete\":" << (cleaned ? "true" : "false");
                // Collect raw diagnostics after cleanup on failure too; preserve the
                // original assertion if this partial inventory has fewer clears.
                if (terminal) data << ",\"terminal_failure_diagnostics_skipped\":true";
                else if (!diagnosticsAttempted) { try { diagnostics(state.fixture.info(),data); } catch (...) {} }
                if (!cleaned) owner.quarantine(); throw;
            }
        }
    }
    catch (const std::exception& error) { failure = error.what(); }
    const auto report = "{\"schema\":\"firedodo-native-finalized-texture-draw-gpu-v1\",\"status\":" + quote(status) +
        ",\"adapter\":" + quote(adapter) + ",\"checks\":" + std::to_string(checks) + ",\"gpu_validation\":" + (gbv ? "true" : "false") +
        ",\"failure\":" + quote(failure) + ",\"process_id\":" + std::to_string(GetCurrentProcessId()) +
        ",\"viewer_contact\":false,\"normal_viewer_activation\":false,\"caller_owned_shared_direct_domain\":true,\"renderer_private_fence_as_stream_domain\":false,\"sampler\":\"LinearMaxLOD0\",\"parity_scope\":\"RGBA8_endpoints_to_same_RGBA32F_base_control\"" + data.str() + "}\n";
    try { writeNew(output,report); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
    std::cout << report; return code;
}
