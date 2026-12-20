// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Empty production owners first: physical-fence identity, not GPU execution.
// The same semantic assertions run against the old and minted-timeline APIs.
#define main retained_texture_fixture_unused_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main
#include "../firedodo_native_geometry_copy_queue.h"
#include <d3dcompiler.h>

namespace
{
constexpr std::uint64_t identityEpoch = 7201;

// Prefer the new API. The old fallback changes only invocation, never the oracle.
template<class Queue>
auto bindTimeline(Queue& queue, QueueKind kind, ID3D12CommandQueue* actual,
    ID3D12Fence* fence, TimelineKey& output, std::uint64_t, int)
    -> decltype(queue.registerConsumerTimeline(kind, actual, fence, output))
{
    return queue.registerConsumerTimeline(kind, actual, fence, output);
}
template<class Queue>
HRESULT bindTimeline(Queue& queue, QueueKind kind, ID3D12CommandQueue* actual,
    ID3D12Fence* fence, TimelineKey& output, std::uint64_t candidate, long)
{
    output = {identityEpoch, candidate, kind};
    const HRESULT hr = queue.registerConsumerTimeline(output, actual, fence);
    if (hr != S_OK) output = {};
    return hr;
}
std::string keyJson(TimelineKey key)
{
    return "{\"epoch\":" + std::to_string(key.deviceEpoch) +
        ",\"identity\":" + std::to_string(key.identity) +
        ",\"kind\":" + std::to_string(static_cast<unsigned>(key.kind)) + "}";
}
struct IdentityState
{
    struct ShaderRead
    {
        Com<ID3D12DescriptorHeap> heap;
        Com<ID3D12Resource> output, readback;
        Com<ID3D12CommandAllocator> allocator;
        Com<ID3D12GraphicsCommandList> list;
    };
    Fixture fixture;
    ViewerTextureInbox inboxA, inboxB;
    NativeCopyTextureCache cacheA, cacheB;
    NativeCopyQueue queueA, queueB;
    Com<ID3D12Fence> sharedFence;
    Com<ID3D12CommandQueue> compute;
    Com<ID3D12Fence> computeFence, computeGate, computeTail;
    Com<ID3D12RootSignature> root;
    Com<ID3D12PipelineState> pso;
    std::vector<std::unique_ptr<ShaderRead>> shaderReads;
    NativeCopyConsumerLease directLease{}, computeLease{};
    bool working = false, computeNeedsDrain = false;
    bool directUncertain = false, computeUncertain = false;
    UINT64 tailValue = 0;
    bool closed = false;
    bool close() noexcept
    {
        if (closed) return true;
        if (working)
        {
            if (computeGate && FAILED(computeGate->Signal(1))) return false;
            if (!fixture.releaseGateNoThrow() || !fixture.drain()) return false;
            if (computeNeedsDrain)
            {
                if (!compute || !computeTail || FAILED(compute->Signal(computeTail.Get(), ++tailValue)) ||
                    !waitFence(computeTail.Get(), tailValue)) return false;
                computeNeedsDrain = false;
            }
            if (directUncertain || computeUncertain)
            { cacheA.poisonUncertainSubmission(E_FAIL); return false; }
            if (directLease.valid() && cacheA.cancel(directLease) != S_OK) return false;
            if (computeLease.valid() && cacheA.queue().cancel(computeLease) != S_OK) return false;
            directLease = {}; computeLease = {};
        }
        const HRESULT a = cacheA.closeNonBlocking(), b = cacheB.closeNonBlocking();
        const HRESULT c = queueA.closeNonBlocking(), d = queueB.closeNonBlocking();
        closed = a == S_OK && b == S_OK && c == S_OK && d == S_OK;
        return closed;
    }
};
class IdentityOwner
{
    std::unique_ptr<IdentityState> state = std::make_unique<IdentityState>();
public:
    IdentityState& get() { return *state; }
    ~IdentityOwner() { if (state && !state->close()) (void)state.release(); }
};
void identityCases(IdentityState& state, std::ostringstream& data)
{
    NativeCopyTextureCacheConfig config;
    config.slotCount = 1; config.uploadBytes = 65536;
    config.destinationBytes = 4 * 65536; config.cpuBytes = 65536;
    config.maxEntries = 1; config.maxVersions = 2;
    ok(state.cacheA.create(state.fixture.device(), state.fixture.direct(), identityEpoch,
        state.inboxA, config), "create first empty texture cache");
    ok(state.cacheB.create(state.fixture.device(), state.fixture.direct(), identityEpoch,
        state.inboxB, config), "create second empty texture cache");
    const auto cacheA = state.cacheA.consumerKey(), cacheB = state.cacheB.consumerKey();
    NativeCopyQueueConfig queueConfig;
    queueConfig.deviceEpoch = identityEpoch; queueConfig.slotCount = 1;
    queueConfig.uploadBytes = 65536; queueConfig.destinationBytes = 4 * 65536;
    queueConfig.maxVersions = 2;
    ok(state.queueA.create(state.fixture.device(), queueConfig), "create first empty texture queue");
    ok(state.queueB.create(state.fixture.device(), queueConfig), "create second empty texture queue");
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE,
        IID_PPV_ARGS(&state.sharedFence)), "create one actual shared fresh fence");
    need(state.sharedFence->GetCompletedValue() == 0, "shared fence is fresh zero");
    TimelineKey first{}, second{};
    const HRESULT firstHr = bindTimeline(state.queueA, QueueKind::Direct,
        state.fixture.direct(), state.sharedFence.Get(), first, 201, 0);
    const HRESULT secondHr = bindTimeline(state.queueB, QueueKind::Direct,
        state.fixture.direct(), state.sharedFence.Get(), second, 202, 0);
    const bool distinct = cacheA != cacheB;
    const bool rejected = FAILED(secondHr) && !second.valid();
    const auto a = state.cacheA.queue().telemetry(), b = state.cacheB.queue().telemetry();
    const auto c = state.queueA.telemetry(), d = state.queueB.telemetry();
    const bool noWork = a.copySubmissions == 0 && b.copySubmissions == 0 &&
        c.copySubmissions == 0 && d.copySubmissions == 0 &&
        a.liveVersions == 0 && b.liveVersions == 0 && c.liveVersions == 0 && d.liveVersions == 0 &&
        a.consumerHolds == 0 && b.consumerHolds == 0 && c.consumerHolds == 0 && d.consumerHolds == 0;
    const bool closed = state.close();
    data << ",\"identity_cases\":{\"completed\":true,\"epoch\":" << identityEpoch
        << ",\"cache_a\":" << keyJson(cacheA) << ",\"cache_b\":" << keyJson(cacheB)
        << ",\"cache_keys_distinct\":" << (distinct ? "true" : "false")
        << ",\"first_bind_hresult_i32\":" << static_cast<std::int32_t>(firstHr)
        << ",\"second_bind_hresult_i32\":" << static_cast<std::int32_t>(secondHr)
        << ",\"first_key\":" << keyJson(first) << ",\"second_key\":" << keyJson(second)
        << ",\"duplicate_physical_fence_rejected\":" << (rejected ? "true" : "false")
        << ",\"no_uploads_or_holds\":" << (noWork ? "true" : "false")
        << ",\"empty_owners_closed\":" << (closed ? "true" : "false") << "}";
    need(noWork, "RED uses only empty owners without enqueue acquire Execute or retire");
    need(closed, "all empty production owners close S_OK");
    need(cacheA.valid() && cacheB.valid() && cacheA.deviceEpoch == identityEpoch &&
        cacheB.deviceEpoch == identityEpoch && cacheA.kind == QueueKind::Direct &&
        cacheB.kind == QueueKind::Direct, "both cache consumer keys are valid same-epoch DIRECT timelines");
    need(firstHr == S_OK && first.valid(), "first owner binds actual fresh physical fence");
    need(distinct, "two texture caches in the same epoch must export distinct consumer timelines");
    need(rejected, "two texture queue owners must not both bind the same physical fence");
}

void crossOwnerCases(IdentityState& state, std::ostringstream& data)
{
    NativeCopyQueue texture;
    NativeGeometryCopyQueue geometry;
    NativeCopyQueueConfig tc; tc.deviceEpoch = identityEpoch; tc.slotCount = 1;
    tc.uploadBytes = 65536; tc.destinationBytes = 4 * 65536; tc.maxVersions = 2;
    NativeGeometryCopyConfig gc; gc.deviceEpoch = identityEpoch; gc.slotCount = 1;
    gc.uploadBytes = 65536; gc.destinationBytes = 4 * 65536; gc.maxVersions = 2;
    ok(texture.create(state.fixture.device(), tc), "cross-owner texture create");
    ok(geometry.create(state.fixture.device(), gc), "cross-owner geometry create");
    const auto copyT = texture.copyTimeline(), copyG = geometry.copyTimeline();
    need(copyT.valid() && copyG.valid() && copyT != copyG && copyT.kind == QueueKind::Copy &&
        copyG.kind == QueueKind::Copy, "real texture and geometry COPY fences get distinct identities");
    Com<ID3D12Fence> first, second;
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&first)), "cross fence first");
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&second)), "cross fence second");
    TimelineKey a{}, b{}, c{}, d{};
    need(texture.registerConsumerTimeline(QueueKind::Direct, state.fixture.direct(), first.Get(), a) == S_OK,
        "texture owns first actual physical fence");
    const HRESULT geometryReject = geometry.registerConsumerTimeline(QueueKind::Direct,
        state.fixture.direct(), first.Get(), b);
    need(FAILED(geometryReject) && !b.valid(), "geometry rejects texture-owned physical fence");
    need(geometry.registerConsumerTimeline(QueueKind::Direct, state.fixture.direct(), second.Get(), c) == S_OK,
        "geometry owns second actual physical fence");
    const HRESULT textureReject = texture.registerConsumerTimeline(QueueKind::Direct,
        state.fixture.direct(), second.Get(), d);
    need(FAILED(textureReject) && !d.valid(), "texture rejects geometry-owned physical fence");
    need(a != c && a != copyT && a != copyG && c != copyT && c != copyG,
        "consumer and COPY identities occupy one collision-free domain");
    need(texture.closeNonBlocking() == S_OK && geometry.closeNonBlocking() == S_OK,
        "cross-owner empty owners close");
    need(texture.create(state.fixture.device(), tc) == S_OK, "new physical COPY fence after explicit close");
    const auto later = texture.copyTimeline();
    need(later.valid() && later != copyT && later != copyG && later != a && later != c,
        "closed timeline identities are never recycled for a new physical fence");
    need(texture.closeNonBlocking() == S_OK, "new empty texture owner closes");
    data << ",\"cross_owner\":{\"completed\":true,\"copy_texture\":" << keyJson(copyT)
        << ",\"copy_geometry\":" << keyJson(copyG) << ",\"later_copy\":" << keyJson(later)
        << ",\"texture_first\":" << keyJson(a) << ",\"geometry_first\":" << keyJson(c)
        << ",\"geometry_reject_i32\":" << static_cast<std::int32_t>(geometryReject)
        << ",\"texture_reject_i32\":" << static_cast<std::int32_t>(textureReject)
        << ",\"copy_keys_distinct\":true,\"consumer_keys_distinct\":true"
        << ",\"no_identity_reuse_after_close\":true,\"empty_owners_closed\":true}";
}

void sharedFenceCases(IdentityState& state, std::ostringstream& data)
{
    NativeCopyQueue texture; NativeGeometryCopyQueue geometry;
    NativeCopyQueueConfig tc; tc.deviceEpoch = identityEpoch; tc.slotCount = 1;
    tc.uploadBytes = 65536; tc.destinationBytes = 4 * 65536; tc.maxVersions = 2;
    NativeGeometryCopyConfig gc; gc.deviceEpoch = identityEpoch; gc.slotCount = 1;
    gc.uploadBytes = 65536; gc.destinationBytes = 4 * 65536; gc.maxVersions = 2;
    need(texture.create(state.fixture.device(), tc) == S_OK, "shared rejection texture owner");
    need(geometry.create(state.fixture.device(), gc) == S_OK, "shared rejection geometry owner");
    Com<ID3D12Fence> original, alias;
    need(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&original)) == S_OK,
        "actual SHARED zero fence creation succeeds");
    struct OwnedHandle { HANDLE value = nullptr; ~OwnedHandle() { if (value) CloseHandle(value); } } handle;
    need(state.fixture.device()->CreateSharedHandle(original.Get(), nullptr, GENERIC_ALL, nullptr, &handle.value) == S_OK &&
        handle.value, "anonymous owned shared fence HANDLE creation succeeds");
    need(state.fixture.device()->OpenSharedHandle(handle.value, IID_PPV_ARGS(&alias)) == S_OK,
        "open own actual shared fence HANDLE on same device");
    Com<ID3D12Fence1> original1, alias1;
    need(original.As(&original1) == S_OK && alias.As(&alias1) == S_OK, "both actual shared fence views support Fence1");
    const auto originalFlags = original1->GetCreationFlags(), aliasFlags = alias1->GetCreationFlags();
    need(originalFlags == D3D12_FENCE_FLAG_SHARED && aliasFlags == D3D12_FENCE_FLAG_SHARED,
        "original and opened alias report actual SHARED creation flag");
    const auto originalCompletion = original->GetCompletedValue(), aliasCompletion = alias->GetCompletedValue();
    need(originalCompletion == 0 && aliasCompletion == 0,
        "shared original and alias are both fresh zero, not stale/signaled inputs");
    Com<ID3D12Device> aDevice, bDevice;
    Com<IUnknown> actualDevice, aIdentity, bIdentity, originalIdentity, aliasIdentity;
    ok(original->GetDevice(IID_PPV_ARGS(&aDevice)), "original shared fence device");
    ok(alias->GetDevice(IID_PPV_ARGS(&bDevice)), "opened shared fence device");
    ok(state.fixture.device()->QueryInterface(IID_PPV_ARGS(&actualDevice)), "fixture canonical device");
    ok(aDevice.As(&aIdentity), "original canonical device"); ok(bDevice.As(&bIdentity), "alias canonical device");
    need(aIdentity.Get() == actualDevice.Get() && bIdentity.Get() == actualDevice.Get() &&
        state.fixture.direct()->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT &&
        state.fixture.device()->GetDeviceRemovedReason() == S_OK,
        "shared rejection uses same healthy device and correct actual DIRECT queue");
    ok(original.As(&originalIdentity), "original canonical fence identity");
    ok(alias.As(&aliasIdentity), "opened canonical fence identity");
    TimelineKey ta{}, tb{}, ga{}, gb{};
    const HRESULT tOriginal = texture.registerConsumerTimeline(QueueKind::Direct, state.fixture.direct(), original.Get(), ta);
    const HRESULT tAlias = texture.registerConsumerTimeline(QueueKind::Direct, state.fixture.direct(), alias.Get(), tb);
    const HRESULT gOriginal = geometry.registerConsumerTimeline(QueueKind::Direct, state.fixture.direct(), original.Get(), ga);
    const HRESULT gAlias = geometry.registerConsumerTimeline(QueueKind::Direct, state.fixture.direct(), alias.Get(), gb);
    need(tOriginal == DXGI_ERROR_UNSUPPORTED && tAlias == DXGI_ERROR_UNSUPPORTED &&
        gOriginal == DXGI_ERROR_UNSUPPORTED && gAlias == DXGI_ERROR_UNSUPPORTED,
        "both production components explicitly reject SHARED flags for original and opened alias");
    need(!ta.valid() && !tb.valid() && !ga.valid() && !gb.valid(), "shared rejection never exports a timeline");
    Com<ID3D12Fence> local;
    need(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&local)) == S_OK,
        "matching healthy local NONE fence control");
    TimelineKey localKey{};
    need(texture.registerConsumerTimeline(QueueKind::Direct, state.fixture.direct(), local.Get(), localKey) == S_OK && localKey.valid(),
        "same owner accepts equivalent fresh NONE fence after shared rejections");
    need(texture.telemetry().copySubmissions == 0 && geometry.telemetry().copySubmissions == 0,
        "shared negative cases never enqueue or submit GPU work");
    need(texture.closeNonBlocking() == S_OK && geometry.closeNonBlocking() == S_OK,
        "shared rejection owners close empty");
    data << ",\"shared_fence\":{\"completed\":true,\"created_and_opened\":true,\"same_device\":true"
        << ",\"correct_direct_queue\":true,\"original_flags\":" << static_cast<unsigned>(originalFlags)
        << ",\"alias_flags\":" << static_cast<unsigned>(aliasFlags) << ",\"original_completion\":" << originalCompletion
        << ",\"alias_completion\":" << aliasCompletion
        << ",\"alias_canonical_IUnknown_equal\":" << (originalIdentity.Get() == aliasIdentity.Get() ? "true" : "false")
        << ",\"texture_original_i32\":" << static_cast<std::int32_t>(tOriginal)
        << ",\"texture_alias_i32\":" << static_cast<std::int32_t>(tAlias)
        << ",\"geometry_original_i32\":" << static_cast<std::int32_t>(gOriginal)
        << ",\"geometry_alias_i32\":" << static_cast<std::int32_t>(gAlias)
        << ",\"empty_output_keys\":true,\"NONE_control_accepted\":true,\"no_enqueue_or_execute\":true,\"empty_owners_closed\":true}";
}

void shaderPipeline(IdentityState& state)
{
    static const char hlsl[] =
        "Texture2D<float4> source:register(t0); RWStructuredBuffer<uint4> result:register(u0);"
        "[numthreads(2,2,1)] void main(uint3 p:SV_DispatchThreadID){"
        "result[p.y*2+p.x]=uint4(round(source.Load(int3(p.xy,0))*255.0));}";
    Com<ID3DBlob> shader, errors, serialized;
    const HRESULT compiled = D3DCompile(hlsl, sizeof(hlsl)-1, "owned-texture-read", nullptr, nullptr,
        "main", "cs_5_0", D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_WARNINGS_ARE_ERRORS, 0, &shader, &errors);
    if (FAILED(compiled)) throw std::runtime_error(errors ? static_cast<const char*>(errors->GetBufferPointer()) : "compute shader compile failed");
    D3D12_DESCRIPTOR_RANGE range{}; range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors = 1;
    D3D12_ROOT_PARAMETER params[2]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable.NumDescriptorRanges = 1; params[0].DescriptorTable.pDescriptorRanges = &range;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    D3D12_ROOT_SIGNATURE_DESC desc{}; desc.NumParameters = 2; desc.pParameters = params;
    ok(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &serialized, &errors), "SRV/UAV root serialize");
    ok(state.fixture.device()->CreateRootSignature(0, serialized->GetBufferPointer(), serialized->GetBufferSize(),
        IID_PPV_ARGS(&state.root)), "SRV/UAV root create");
    D3D12_COMPUTE_PIPELINE_STATE_DESC ps{}; ps.pRootSignature = state.root.Get();
    ps.CS = {shader->GetBufferPointer(), shader->GetBufferSize()};
    ok(state.fixture.device()->CreateComputePipelineState(&ps, IID_PPV_ARGS(&state.pso)), "actual compute PSO");
}

IdentityState::ShaderRead& recordShaderRead(IdentityState& state, const NativeCopyTextureView& texture,
    D3D12_COMMAND_LIST_TYPE kind)
{
    state.shaderReads.push_back(std::make_unique<IdentityState::ShaderRead>());
    auto& read = *state.shaderReads.back(); auto* device = state.fixture.device();
    D3D12_DESCRIPTOR_HEAP_DESC hd{}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = 1; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    ok(device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&read.heap)), "immutable source SRV heap");
    device->CreateShaderResourceView(texture.texture, &texture.srv, read.heap->GetCPUDescriptorHandleForHeapStart());
    D3D12_RESOURCE_DESC bd{}; bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = 64;
    bd.Height = bd.DepthOrArraySize = bd.MipLevels = 1; bd.SampleDesc.Count = 1;
    bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; bd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    ok(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COMMON,
        nullptr, IID_PPV_ARGS(&read.output)), "shader-owned DEFAULT UAV result");
    heap.Type = D3D12_HEAP_TYPE_READBACK; bd.Flags = D3D12_RESOURCE_FLAG_NONE;
    ok(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST,
        nullptr, IID_PPV_ARGS(&read.readback)), "shader result readback");
    ok(device->CreateCommandAllocator(kind, IID_PPV_ARGS(&read.allocator)), "consumer shader allocator");
    ok(device->CreateCommandList(0, kind, read.allocator.Get(), state.pso.Get(),
        IID_PPV_ARGS(&read.list)), "consumer shader command list");
    D3D12_RESOURCE_BARRIER barrier{}; barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = texture.texture; barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    read.list->ResourceBarrier(1, &barrier);
    auto outputBegin = barrier; outputBegin.Transition.pResource = read.output.Get();
    outputBegin.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    read.list->ResourceBarrier(1, &outputBegin);
    ID3D12DescriptorHeap* heaps[]{read.heap.Get()}; read.list->SetDescriptorHeaps(1, heaps);
    read.list->SetComputeRootSignature(state.root.Get());
    read.list->SetComputeRootDescriptorTable(0, read.heap->GetGPUDescriptorHandleForHeapStart());
    read.list->SetComputeRootUnorderedAccessView(1, read.output->GetGPUVirtualAddress());
    read.list->Dispatch(1, 1, 1);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    read.list->ResourceBarrier(1, &barrier);
    barrier.Transition.pResource = read.output.Get(); barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    read.list->ResourceBarrier(1, &barrier);
    read.list->CopyBufferRegion(read.readback.Get(), 0, read.output.Get(), 0, 64);
    ok(read.list->Close(), "close actual shader consumer");
    return read;
}

void compareShader(IdentityState::ShaderRead& read, const std::vector<std::uint8_t>& expected,
    const std::vector<std::uint8_t>& newer)
{
    const D3D12_RANGE range{0, 64}; void* mapped = nullptr;
    ok(read.readback->Map(0, &range, &mapped), "map shader-produced bytes only after actual retirement");
    const auto* actual = static_cast<const std::uint32_t*>(mapped);
    bool exact = true, differs = false;
    for (std::size_t n = 0; n < 16; ++n) { exact = exact && actual[n] == expected[n]; differs = differs || actual[n] != newer[n]; }
    const D3D12_RANGE noWrite{0,0}; read.readback->Unmap(0, &noWrite);
    need(exact, "actual SRV-load shader UAV bytes equal immutable old N CPU reference");
    need(differs, "actual SRV-load shader result differs from newly published N+1");
}

void shaderConsumerCases(IdentityState& state, std::ostringstream& data)
{
    state.closed = false; state.working = true;
    NativeCopyTextureCacheConfig cfg; cfg.slotCount = 1; cfg.uploadBytes = 65536;
    cfg.destinationBytes = 4 * 65536; cfg.cpuBytes = 65536; cfg.maxEntries = 1; cfg.maxVersions = 2;
    need(state.cacheA.create(state.fixture.device(), state.fixture.direct(), identityEpoch, state.inboxA, cfg) == S_OK,
        "real texture cache for shader-consumer retention");
    state.inboxA.configure(true, identityEpoch);
    const auto token = ViewerTextureInbox::allocateResourceToken();
    auto offer = [&](std::uint8_t seed) {
        auto raw = pixels(seed); auto prepared = state.inboxA.prepareRaw(token, raw.data(), raw.size(), 2, 2, 4, 0);
        need(bool(prepared), "reserve immutable shader test pixels");
        std::fill(raw.begin(), raw.end(), std::uint8_t{0});
        need(state.inboxA.publish(std::move(prepared)), "publish independent CPU-owned pixels");
    };
    auto published = [&](std::uint64_t previous) {
        const auto start = GetTickCount64(); SkyTextureSnapshot result;
        for (;;) {
            ok(state.cacheA.pump(1, 65536), "bounded actual texture cache publication pump");
            if (state.cacheA.published(token, result) && result.revision > previous) return result;
            if (GetTickCount64()-start >= 5000) throw std::runtime_error("shader texture COPY timeout");
            Sleep(1);
        }
    };
    offer(83); const auto old = published(0);
    NativeCopyTextureTicket oldTicket{}; NativeCopyTextureView initial{};
    need(state.cacheA.view(token, old.revision, oldTicket, initial) == S_OK, "observe actual published N");
    D3D12_COMMAND_QUEUE_DESC qd{}; qd.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
    ok(state.fixture.device()->CreateCommandQueue(&qd, IID_PPV_ARGS(&state.compute)), "actual independent COMPUTE queue");
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.computeFence)), "fresh exclusive COMPUTE completion fence");
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.computeGate)), "separate test-only COMPUTE gate");
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.computeTail)), "separate failure-cleanup COMPUTE tail");
    TimelineKey computeKey{};
    need(state.cacheA.queue().registerConsumerTimeline(QueueKind::Compute, state.compute.Get(), state.computeFence.Get(), computeKey) == S_OK,
        "bind actual COMPUTE queue fence identity");
    const auto directKey = state.cacheA.consumerKey(), copyKey = state.cacheA.queue().copyTimeline();
    need(computeKey != directKey && computeKey != copyKey && directKey != copyKey,
        "COPY DIRECT COMPUTE physical fences have distinct minted identities");
    NativeCopyTextureView directView{}, computeView{};
    need(state.cacheA.acquire(token, old.revision, state.directLease, directView) == S_OK, "hold exact N for DIRECT before record");
    need(state.cacheA.queue().acquire(oldTicket, computeKey, state.computeLease, computeView) == S_OK,
        "hold exact same N for future COMPUTE before record");
    shaderPipeline(state);
    auto& directRead = recordShaderRead(state, directView, D3D12_COMMAND_LIST_TYPE_DIRECT);
    auto& computeRead = recordShaderRead(state, computeView, D3D12_COMMAND_LIST_TYPE_COMPUTE);
    state.fixture.blockConsumer(); state.fixture.markExternalExecutionPossible(); state.directUncertain = true;
    ID3D12CommandList* directLists[]{directRead.list.Get()}; state.fixture.direct()->ExecuteCommandLists(1, directLists);
    CompletionPoint directPoint{};
    need(state.cacheA.seal(state.directLease, directPoint) == S_OK, "seal only after actual DIRECT shader Execute");
    state.directLease = {}; state.directUncertain = false;
    offer(157); const auto newer = published(old.revision);
    NativeCopyTextureTicket newTicket{}; NativeCopyTextureView latest{};
    need(state.cacheA.view(token, newer.revision, newTicket, latest) == S_OK && newTicket.serial != oldTicket.serial,
        "N+1 publishes independently while N shader consumer is blocked");
    const auto copyDone = state.cacheA.queue().telemetry();
    need(copyDone.copySubmissions == 2 && copyDone.copyCompletions == 2 && copyDone.uploadBytesInUse == 0 &&
        copyDone.liveVersions == 2 && copyDone.consumerHolds == 1, "COPY staging retires while old N is protected by GPU and idle lease");
    state.fixture.releaseConsumer(); need(state.fixture.drain(), "actual DIRECT shader completes and returns source to COMMON");
    ok(state.cacheA.pump(0,0), "observe DIRECT completion without discarding future COMPUTE hold");
    const auto afterDirect = state.cacheA.queue().telemetry();
    need(afterDirect.liveVersions == 2 && afterDirect.residentDestinationBytes == copyDone.residentDestinationBytes &&
        afterDirect.consumerHolds == 1, "finished DIRECT cannot release N before COMPUTE lease is submitted");
    compareShader(directRead, pixels(83), pixels(157));
    // Textures lack simultaneous-access flags. CPU-observed DIRECT completion
    // above orders its COMMON transition before COMPUTE's actual Execute.
    state.computeNeedsDrain = true;
    ok(state.compute->Wait(state.computeGate.Get(), 1), "separate test gate blocks COMPUTE shader");
    state.computeUncertain = true; ID3D12CommandList* computeLists[]{computeRead.list.Get()};
    state.compute->ExecuteCommandLists(1, computeLists);
    CompletionPoint computePoint{};
    need(state.cacheA.queue().seal(state.computeLease, computePoint) == S_OK, "seal only after actual COMPUTE shader Execute");
    state.computeLease = {}; state.computeUncertain = false;
    need(directPoint.value == 1 && computePoint.value == 1 && directPoint.timeline != computePoint.timeline,
        "equal scalar fence values are not interchangeable completion evidence");
    need(state.computeFence->GetCompletedValue() == 0, "actual COMPUTE fence is blocked before shader execution");
    ok(state.cacheA.pump(0,0), "COPY and DIRECT completion do not satisfy COMPUTE");
    const auto blocked = state.cacheA.queue().telemetry();
    need(blocked.liveVersions == 2 && blocked.residentDestinationBytes == copyDone.residentDestinationBytes &&
        blocked.consumerHolds == 0 && state.cacheA.queue().retire(oldTicket) == S_FALSE,
        "sealed but pending COMPUTE shader prevents old DEFAULT retirement");
    ok(state.computeGate->Signal(1), "release only test COMPUTE gate");
    ok(state.compute->Signal(state.computeTail.Get(), ++state.tailValue), "test-only COMPUTE retirement proof");
    need(waitFence(state.computeTail.Get(), state.tailValue), "actual COMPUTE shader tail completes");
    state.computeNeedsDrain = false;
    compareShader(computeRead, pixels(83), pixels(157));
    ok(state.cacheA.pump(0,0), "observe exact COMPUTE completion and reclaim old N");
    const auto retired = state.cacheA.queue().telemetry();
    need(retired.liveVersions == 1 && retired.residentDestinationBytes < blocked.residentDestinationBytes &&
        retired.copySubmissions == 2 && retired.copyCompletions == 2, "old N retires only after its actual shader consumers finish");
    NativeCopyTextureView stale{};
    need(FAILED(state.cacheA.queue().ready(oldTicket, stale)) && !stale.texture, "retired N ticket cannot alias N+1");
    need(state.cacheA.view(token, newer.revision, newTicket, latest) == S_OK, "current N+1 remains ready after old retirement");
    need(state.close(), "shader read owners safely close after both real queues retire");
    data << ",\"shader_consumers\":{\"completed\":true,\"direct_dispatches\":1,\"compute_dispatches\":1"
        << ",\"shader_output_uint32_values_per_queue\":16,\"output_byte_pairs\":2"
        << ",\"direct_key\":" << keyJson(directKey) << ",\"compute_key\":" << keyJson(computeKey)
        << ",\"copy_key\":" << keyJson(copyKey) << ",\"direct_signal\":" << directPoint.value
        << ",\"compute_signal\":" << computePoint.value << ",\"source_n_revision\":" << old.revision
        << ",\"published_n1_revision\":" << newer.revision
        << ",\"versions_after_direct\":" << afterDirect.liveVersions << ",\"versions_compute_blocked\":" << blocked.liveVersions
        << ",\"versions_after_compute\":" << retired.liveVersions
        << ",\"destination_bytes_blocked\":" << blocked.residentDestinationBytes
        << ",\"destination_bytes_retired\":" << retired.residentDestinationBytes
        << ",\"copy_submissions\":" << retired.copySubmissions << ",\"copy_completions\":" << retired.copyCompletions
        << ",\"source_common_handoff_ordered\":true,\"exact_old_n_shader_bytes\":true,\"differs_from_n1\":true"
        << ",\"n1_published_while_direct_blocked\":true,\"direct_done_compute_pending_keeps_n\":true"
        << ",\"no_writes_through_texture_read_lease\":true,\"safe_close\":true}";
}
void captureDiagnostics(ID3D12InfoQueue* info, std::ostringstream& data)
{
    unsigned errors = 0, corruptions = 0, warnings = 0;
    data << ",\"debug\":{\"discarded\":" << info->GetNumMessagesDiscardedByMessageCountLimit() << ",\"messages\":[";
    for (UINT64 n = 0; n < info->GetNumStoredMessages(); ++n)
    {
        SIZE_T bytes = 0; ok(info->GetMessage(n, nullptr, &bytes), "capture diagnostic size");
        std::vector<std::uint8_t> raw(bytes); auto* message = reinterpret_cast<D3D12_MESSAGE*>(raw.data());
        ok(info->GetMessage(n, message, &bytes), "capture actual diagnostic");
        if (n) data << ',';
        data << "{\"id\":" << static_cast<unsigned>(message->ID) << ",\"severity\":" << static_cast<unsigned>(message->Severity)
            << ",\"description\":" << quote(message->pDescription ? message->pDescription : "") << '}';
        errors += message->Severity == D3D12_MESSAGE_SEVERITY_ERROR;
        corruptions += message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION;
        warnings += message->Severity == D3D12_MESSAGE_SEVERITY_WARNING;
    }
    data << "],\"errors\":" << errors << ",\"corruptions\":" << corruptions << ",\"warnings\":" << warnings << '}';
}
}
int main(int argc, char** argv)
{
    std::filesystem::path output; bool gbv = false;
    for (int n = 1; n < argc; ++n)
    {
        const std::string arg = argv[n];
        if (arg == "--output" && n + 1 < argc) output = std::filesystem::u8path(argv[++n]);
        else if (arg == "--gpu-validation") gbv = true;
        else return 2;
    }
    if (output.empty() || std::filesystem::exists(output) ||
        !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string adapter, failure, status = "FAIL"; int code = 1; std::ostringstream data;
    unsigned warnings = 0;
    try
    {
        IdentityOwner owner; auto& state = owner.get();
        if (!state.fixture.initialize(gbv, adapter))
        { status = "NOT_RUN"; code = 77; failure = "Hardware/debug/validation prerequisite unavailable"; }
        else
        {
            // Save both bug observations and close all empty owners before either oracle can throw.
            try { identityCases(state, data); crossOwnerCases(state, data); sharedFenceCases(state, data); shaderConsumerCases(state, data); }
            catch (...) { captureDiagnostics(state.fixture.info(), data); warnings = checkDebug(state.fixture.info()); throw; }
            captureDiagnostics(state.fixture.info(), data);
            warnings = checkDebug(state.fixture.info());
            need(warnings == 0, "no texture timeline identity validation warnings");
            status = "PASS"; code = 0;
        }
    }
    catch (const std::exception& error) { failure = error.what(); }
    const std::string report = "{\"schema\":\"firedodo-texture-timeline-identity-gpu-v1\",\"status\":" + quote(status) +
        ",\"adapter\":" + quote(adapter) + ",\"gpu_validation\":" + (gbv ? "true" : "false") +
        ",\"checks\":" + std::to_string(checks) + ",\"failure\":" + quote(failure) +
        ",\"validation_warnings\":" + std::to_string(warnings) +
        ",\"viewer_contact\":false,\"enqueue_acquire_execute_retire_used\":true" + data.str() + "}\n";
    try { writeNew(output, report); }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
    std::cout << report; return code;
}
