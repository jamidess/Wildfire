// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual bounded geometry COPY and passive lookups. No raster or viewer.
#define FIREDODO_GEOMETRY_CACHE_TEST_HOOKS
#define FIREDODO_PUBLISHED_COPY_ONCE_ENTRY firedodo_geometry_frame_reference_entry
#include "firedodo_native_published_copy_once_test.cpp"
#undef FIREDODO_PUBLISHED_COPY_ONCE_ENTRY
#include "../firedodo_native_geometry_frame_budget.h"

namespace
{
struct LowCase
{
    NativeGeometryCache cache;
    Com<ID3D12Fence> consumerFence;
    TimelineKey consumer;
    GeometryFrameBudget frames;
    NativeGeometryCachePumpReceipt lastFrameWork{};
};
struct FrameGate { Com<ID3D12CommandQueue> queue; Com<ID3D12Fence> fence; UINT64 value = 1; };
struct FrameRead
{
    NativeCopyGeometryBinding packetBinding;
    LowCase* low = nullptr;
    NativeGeometryCacheLease lowLease{};
    NativeGeometryCopyView view{};
    Com<ID3D12Resource> bytes;
    Com<ID3D12CommandAllocator> allocator;
    Com<ID3D12GraphicsCommandList> list;
    Com<ID3D12Fence> downstream;
    GrassSnapshot expected;
    std::uint64_t vertexBytes = 0, indexBytes = 0;
    bool uncertain = false, verified = false;
};
struct FrameState
{
    Fixture fixture;
    GrassGeometryCache service;
    std::vector<std::unique_ptr<LowCase>> lows;
    std::vector<std::unique_ptr<GrassGeometryCopyPacket>> packets;
    std::vector<std::unique_ptr<FrameRead>> reads;
    std::vector<FrameGate> gates;
    GrassSnapshot six, four;
    unsigned bytePairs = 0;
    bool terminal() const noexcept
    {
        for (const auto& read : reads) if (read->uncertain) return true;
        if (FAILED(service.failureReason())) return true;
        for (const auto& low : lows) if (FAILED(low->cache.failureReason())) return true;
        return false;
    }
    bool close() noexcept
    {
        if (terminal()) return false;
        for (const auto& gate : gates) if (FAILED(gate.fence->Signal(gate.value))) return false;
        if (!fixture.releaseGateNoThrow() || !fixture.drain()) return false;
        for (const auto& read : reads)
        {
            read->packetBinding = {};
            if (read->lowLease.geometry.valid())
            { if (!read->low || read->low->cache.cancel(read->lowLease) != S_OK) return false; read->lowLease = {}; }
        }
        const auto start = GetTickCount64();
        for (const auto& packet : packets) for (;;)
        {
            const auto hr = packet->closeNonBlocking(); if (hr == S_OK) break;
            if (FAILED(hr) || GetTickCount64()-start >= 5000) return false; Sleep(1);
        }
        for (;;)
        {
            const auto hr = service.closeNonBlocking(); if (hr == S_OK) break;
            if (FAILED(hr) || GetTickCount64()-start >= 5000) return false; Sleep(1);
        }
        for (const auto& low : lows) for (;;)
        {
            const auto hr = low->cache.closeNonBlocking(); if (hr == S_OK) break;
            if (FAILED(hr) || GetTickCount64()-start >= 5000) return false; Sleep(1);
        }
        return !terminal();
    }
};
class FrameOwner
{
    std::unique_ptr<FrameState> m = std::make_unique<FrameState>();
public:
    FrameState& get() { return *m; }
    void quarantine() noexcept { (void)m.release(); }
    ~FrameOwner() { if (m && !m->close()) (void)m.release(); }
};
GrassSnapshot frameSource(unsigned count, std::uint64_t revision, bool changed = false)
{
    SkyTextureSnapshot texture; texture.resource = 100; texture.revision = 1;
    SkyTextureMip mip; mip.width = mip.height = 1; mip.bytes = MipByteBuffer(4,255); texture.mips.push_back(std::move(mip));
    std::vector<GrassVertex> vertices(count); std::vector<std::uint32_t> indices(count*3);
    for (unsigned n = 0; n < count; ++n)
    {
        auto& vertex = vertices[n]; vertex.position = {float(n%8)/16.f-.25f+(changed ? .125f : 0),float(n/8)/16.f-.25f,.5f};
        vertex.normal = {0,0,1}; vertex.uv = {float(n%8)/8.f,float(n/8)/16.f}; vertex.color = {128,255,64,255};
    }
    for (std::size_t n = 0; n < indices.size(); ++n) indices[n] = static_cast<std::uint32_t>(n%count);
    GrassDrawSource draw; draw.resource = 101; draw.revision = revision; draw.vertices = vertices.data(); draw.vertexCount = vertices.size();
    draw.indices = indices.data(); draw.indexCount = indices.size(); draw.texture = &texture;
    GrassSnapshot result; need(result.capture({40,epoch,ownerId,revision},&draw,1) == GrassCheck::Ready,"capture bounded immutable Grass-layout byte source without a GPU texture"); return result;
}
std::uint64_t payload(const GrassSnapshot& source)
{ return source.vertices().size()*sizeof(GrassVertex)+source.indices().size()*sizeof(std::uint32_t); }
GeometrySnapshotSource lowSource(const GrassSnapshot& source, std::uint64_t resource, std::uint64_t revision)
{
    return {resource,revision,reinterpret_cast<const std::uint8_t*>(source.vertices().data()),source.vertices().size()*sizeof(GrassVertex),
        static_cast<std::uint32_t>(sizeof(GrassVertex)),source.indices().data(),source.indices().size()};
}
void checked(GeometryCacheCheck value)
{
    need(value == GeometryCacheCheck::Ready || value == GeometryCacheCheck::Accepted || value == GeometryCacheCheck::PendingCopy ||
        value == GeometryCacheCheck::FrameBudget || value == GeometryCacheCheck::UploadFull || value == GeometryCacheCheck::VersionsFull || value == GeometryCacheCheck::ResidentBudget,
        "bounded cache returns an explicit healthy progress or retryable budget status");
}
bool sameReceipt(const NativeGeometryCachePumpReceipt& a, const NativeGeometryCachePumpReceipt& b)
{
    return a.recoveredJobs == b.recoveredJobs && a.admittedJobs == b.admittedJobs && a.attemptedJobs == b.attemptedJobs && a.submittedJobs == b.submittedJobs &&
        a.recoveredPayloadBytes == b.recoveredPayloadBytes && a.admittedPayloadBytes == b.admittedPayloadBytes &&
        a.attemptedPayloadBytes == b.attemptedPayloadBytes && a.submittedPayloadBytes == b.submittedPayloadBytes;
}
void receipt(const NativeGeometryCachePumpReceipt& r, unsigned recovered, unsigned admitted, std::uint64_t recoveredBytes,
    std::uint64_t admittedBytes, unsigned submitted, std::uint64_t submittedBytes)
{
    need(r.recoveredJobs == recovered && r.admittedJobs == admitted && r.recoveredPayloadBytes == recoveredBytes && r.admittedPayloadBytes == admittedBytes &&
        r.chargedJobs() == recovered+admitted && r.chargedPayloadBytes() == recoveredBytes+admittedBytes && r.submittedJobs == submitted && r.submittedPayloadBytes == submittedBytes &&
        r.attemptedJobs == submitted && r.attemptedPayloadBytes == submittedBytes,"actual receipt charges recovered plus fresh staging once and preserves successful Execute totals");
}
std::size_t gateQueue(FrameState& state, ID3D12CommandQueue* queue)
{
    FrameGate gate; gate.queue = queue; ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate.fence)),"fresh test-only queue gate");
    state.gates.push_back(gate); ok(queue->Wait(gate.fence.Get(),1),"queue real work behind separate test gate before admission"); return state.gates.size()-1;
}
void release(FrameState& state, std::size_t gate)
{ ok(state.gates[gate].fence->Signal(state.gates[gate].value),"release only an independent test gate"); }
LowCase& lowCase(FrameState& state)
{
    auto owned = std::make_unique<LowCase>(); state.lows.push_back(std::move(owned)); auto& item = *state.lows.back();
    NativeGeometryCacheConfig config; config.maxEntries = config.maxPendingJobs = 2; config.cpuBytes = 65536;
    config.copy.deviceEpoch = epoch; config.copy.slotCount = 2; config.copy.uploadBytes = 16384; config.copy.destinationBytes = 8*65536; config.copy.maxVersions = 4;
    need(item.cache.create(state.fixture.device(),config) == S_OK,"create actual bounded low geometry cache");
    ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&item.consumerFence)),"owned low-cache registered DIRECT fence");
    need(item.cache.registerConsumerTimeline(QueueKind::Direct,state.fixture.direct(),item.consumerFence.Get(),item.consumer) == S_OK && item.consumer.valid(),
        "register actual caller DIRECT queue/fence domain before any geometry use");
    need(item.frames.configure(epoch,item.consumer.identity) == GeometryFrameBudgetCheck::Ready,"bind portable frame permit to actual low consumer installation"); return item;
}
GeometryCacheHandle registered(LowCase& item, std::uint64_t resource)
{ GeometryCacheHandle handle; need(item.cache.registerResource(resource,handle) == GeometryCacheCheck::Ready && handle.valid(),"register independent stable logical geometry source"); return handle; }
GrassGeometryCopyPacket& packet(FrameState& state, const GrassSnapshot& source, GrassGeometryFamily family)
{
    auto owned = std::make_unique<GrassGeometryCopyPacket>(); state.packets.push_back(std::move(owned)); auto& out = *state.packets.back();
    need(out.createCached(state.service,source,family) == S_OK && out.usesCache(),"packet uses actual caller-frame geometry service"); return out;
}
void passivePacket(GrassGeometryCopyPacket& packet, const GrassSnapshot& source)
{
    const auto hr = packet.poll(); need(hr == S_OK || hr == E_PENDING,"passive packet observes bounded progress only"); NativeGeometryCopyView view;
    const auto found = packet.view(source,view); need(found == S_OK || (found == E_PENDING && !view.vertexBuffer),"passive view never invents a ready physical version");
}
void waitPacket(GrassGeometryCopyPacket& packet)
{
    const auto start = GetTickCount64(); for (;;)
    { const auto hr = packet.poll(); if (hr == S_OK) break; need(hr == E_PENDING,"passive packet waits only for actual submitted COPY"); if (GetTickCount64()-start >= 5000) throw std::runtime_error("frame passive publication timeout"); Sleep(1); }
}
NativeGeometryCacheView waitLow(LowCase& item, GeometryCacheHandle handle, std::uint64_t revision)
{
    const auto start = GetTickCount64(); NativeGeometryCacheView view;
    for (;;)
    {
        NativeGeometryCachePumpReceipt work; checked(item.cache.pumpBounded(0,0,work)); receipt(work,0,0,0,0,0,0);
        const auto found = item.cache.exact(handle,revision,view); if (found == GeometryCacheCheck::Ready) return view;
        need(found == GeometryCacheCheck::PendingCopy,"all-zero publication waits for exact previously submitted revision"); if (GetTickCount64()-start >= 5000) throw std::runtime_error("frame low publication timeout"); Sleep(1);
    }
}
FrameRead& recordRead(FrameState& state, const GrassSnapshot& expected, GrassGeometryCopyPacket* packetOwner,
    LowCase* low = nullptr, const NativeGeometryCacheView* cached = nullptr)
{
    auto owned = std::make_unique<FrameRead>(); state.reads.push_back(std::move(owned)); auto& read = *state.reads.back(); read.expected = expected; read.low = low;
    if (packetOwner)
    { need(read.packetBinding.create(*packetOwner,expected) == S_OK && read.packetBinding.acquire() == S_OK,"acquire actual packet geometry read before any Execute"); read.view = read.packetBinding.view(); }
    else need(low && cached && low->cache.acquire(*cached,low->consumer,read.lowLease,read.view) == S_OK,"acquire exact low-cache version in its registered DIRECT domain");
    D3D12_HEAP_PROPERTIES vh{},ih{};
    need(read.view.vertexBuffer && read.view.indexBuffer && read.view.vertexBuffer->GetHeapProperties(&vh,nullptr) == S_OK && read.view.indexBuffer->GetHeapProperties(&ih,nullptr) == S_OK &&
        vh.Type == D3D12_HEAP_TYPE_DEFAULT && ih.Type == D3D12_HEAP_TYPE_DEFAULT,"both actual geometry resources use DEFAULT heaps");
    read.vertexBytes = expected.vertices().size()*sizeof(GrassVertex); read.indexBytes = expected.indices().size()*sizeof(std::uint32_t);
    need(read.view.vertexView.SizeInBytes == read.vertexBytes && read.view.vertexView.StrideInBytes == sizeof(GrassVertex) && read.view.indexView.SizeInBytes == read.indexBytes &&
        read.view.indexView.Format == DXGI_FORMAT_R32_UINT,"physical VB/IB views preserve every accepted layout and byte range");
    D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_READBACK; D3D12_RESOURCE_DESC desc{}; desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = read.vertexBytes+read.indexBytes; desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1; desc.SampleDesc.Count = 1; desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ok(state.fixture.device()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&read.bytes)),"independent geometry byte readback allocation");
    ok(state.fixture.device()->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&read.allocator)),"byte oracle allocator");
    ok(state.fixture.device()->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,read.allocator.Get(),nullptr,IID_PPV_ARGS(&read.list)),"byte oracle command list");
    ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&read.downstream)),"separate downstream test read proof");
    read.list->CopyBufferRegion(read.bytes.Get(),0,read.view.vertexBuffer,0,read.vertexBytes);
    read.list->CopyBufferRegion(read.bytes.Get(),read.vertexBytes,read.view.indexBuffer,0,read.indexBytes); ok(read.list->Close(),"close actual byte commands");
    read.uncertain = true; if (packetOwner) read.packetBinding.executionPossible(); state.fixture.markExternalExecutionPossible();
    ID3D12CommandList* lists[]{read.list.Get()}; state.fixture.direct()->ExecuteCommandLists(1,lists);
    if (packetOwner) need(read.packetBinding.sealSubmitted() == S_OK,"seal packet only after actual DIRECT Execute");
    else { CompletionPoint point; need(low->cache.seal(read.lowLease,point) == S_OK && point.timeline == low->consumer,"low read seals its exact registered domain"); read.lowLease = {}; }
    need(state.fixture.direct()->Signal(read.downstream.Get(),1) == S_OK,"signal only test-owned downstream fence on actual queue after production seal"); read.uncertain = false; return read;
}
void verifyRead(FrameState& state, FrameRead& read)
{
    need(state.fixture.drain() && waitFence(read.downstream.Get(),1),"actual byte commands and registered seals retire before CPU mapping");
    void* memory = nullptr; D3D12_RANGE range{0,static_cast<SIZE_T>(read.vertexBytes+read.indexBytes)}; ok(read.bytes->Map(0,&range,&memory),"map retired independent byte oracle");
    const bool vertex = !std::memcmp(memory,read.expected.vertices().data(),static_cast<std::size_t>(read.vertexBytes));
    const bool index = !std::memcmp(static_cast<const std::uint8_t*>(memory)+read.vertexBytes,read.expected.indices().data(),static_cast<std::size_t>(read.indexBytes));
    D3D12_RANGE empty{0,0}; read.bytes->Unmap(0,&empty); need(vertex && index,"EVERY DEFAULT vertex/R32-index byte equals independent accepted CPU source");
    read.packetBinding = {}; read.verified = true; ++state.bytePairs;
}
std::string externalFrames(FrameState& state)
{
    auto config = GrassGeometryCache::defaultConfig(); config.cpuBytes = 65536; config.copy.slotCount = 2; config.copy.uploadBytes = 16384; config.copy.destinationBytes = 8*65536;
    need(state.service.create(state.fixture.device(),state.fixture.direct(),epoch,config,GrassGeometryProgressMode::CallerFrameBudget) == S_OK && state.service.frameDriven(),"explicit immutable external-frame service profile selected");
    need(state.service.advanceFrame(10,2,8192) == S_OK,"empty first frame consumes quota before late packets exist"); receipt(state.service.telemetry().lastFrameWork,0,0,0,0,0,0);
    need(state.service.advanceFrame(11,0,0) == S_OK,"fresh deliberate all-zero frame also consumes quota before late packets exist");
    auto& a = packet(state,state.six,GrassGeometryFamily::Simple); auto& b = packet(state,state.four,GrassGeometryFamily::Grass);
    for (unsigned n = 0; n < 3; ++n) { passivePacket(a,state.six); passivePacket(b,state.four); }
    const auto before = state.service.telemetry();
    need(before.cache.copy.copySubmissions == 0 && before.cache.copy.uploadBytesInUse == 0 && before.cache.copy.residentDestinationBytes == 0,"late CPU admission and repeated passive lookups perform no staging/allocation/COPY");
    need(state.service.advanceFrame(11,8,65536) == E_PENDING && state.service.advanceFrame(10,8,65536) == E_PENDING,"same or stale frame cannot raise consumed empty-frame quota");
    need(state.service.telemetry().framePumps == 2 && state.service.telemetry().lastFrame == 11 && sameReceipt(state.service.telemetry().lastFrameWork,before.lastFrameWork),"duplicate/stale probes retain scoped highwater and last real frame receipt");
    const auto gate = gateQueue(state,state.service.copyQueueForTesting()); need(state.service.advanceFrame(12,2,8192) == S_OK,"fresh8KiB frame admits fitting6KiB source only");
    auto charged = state.service.telemetry(); receipt(charged.lastFrameWork,0,1,0,6144,1,6144);
    need(charged.cache.copy.copySubmissions == 1 && charged.cache.pendingJobs == 1 && charged.cache.copy.inFlightCopies == 1,"byte budget rather than second physical slot stops4KiB admission");
    for (unsigned n = 0; n < 3; ++n) { passivePacket(a,state.six); passivePacket(b,state.four); }
    need(state.service.advanceFrame(12,8,65536) == E_PENDING && state.service.advanceFrame(11,8,65536) == E_PENDING &&
        sameReceipt(state.service.telemetry().lastFrameWork,charged.lastFrameWork) && state.service.telemetry().cache.copy.copySubmissions == 1,"passive/same/stale/changed-cap calls do not erase charge or admit extra work");
    need(state.service.advanceFrame(13,2,8192) == S_OK,"next frame fairly admits remaining4KiB source"); receipt(state.service.telemetry().lastFrameWork,0,1,0,4096,1,4096);
    need(state.service.telemetry().cache.copy.copySubmissions == 2 && state.service.telemetry().cache.copy.inFlightCopies == 2,"two actual COPY jobs really wait behind independent gate");
    release(state,gate); waitPacket(a); waitPacket(b); auto& ar = recordRead(state,state.six,&a); verifyRead(state,ar); auto& br = recordRead(state,state.four,&b); verifyRead(state,br);
    need(a.closeNonBlocking() == S_OK && b.closeNonBlocking() == S_OK && state.service.telemetry().activePackets == 0,"byte binding borrows release before packet close");
    need(state.service.telemetry().framePumps == 4 && state.service.telemetry().duplicateFramePolls >= 2 && state.service.telemetry().staleFramePolls >= 2,"actual service reports consumed frames and passive rejections separately");
    return "{\"name\":\"external_frame_split_and_passive_lookups\",\"completed\":true,\"payloads\":[6144,4096],\"frame_byte_cap\":8192,\"copy_jobs\":2,\"byte_pairs\":2,\"empty_frame_consumed\":true,\"zero_frame_consumed\":true,\"late_packets_passive\":true,\"same_stale_changed_cap_no_admit\":true,\"last_receipt_preserved\":true,\"next_frame_fair\":true,\"actual_copy_gate\":true}";
}
std::string zeroCapsAndExact(FrameState& state)
{
    auto& item = lowCase(state); const auto handle = registered(item,7001); const auto source = lowSource(state.six,7001,1);
    need(item.cache.update(handle,source) == GeometryCacheCheck::Accepted,"accept exactN1 CPU snapshot"); NativeGeometryCachePumpReceipt work;
    for (unsigned choice = 0; choice < 3; ++choice)
    { checked(item.cache.pumpBounded(choice < 2 ? 0u : 2u,choice == 1 ? 8192ull : 0ull,work)); receipt(work,0,0,0,0,0,0); }
    need(item.cache.telemetry().copy.copySubmissions == 0 && item.cache.telemetry().copy.residentDestinationBytes == 0,"any zero cap prevents new GPU enqueue as well as Execute");
    const auto gate = gateQueue(state,item.cache.copyQueueForTesting()); checked(item.cache.pumpBounded(1,8192,work)); receipt(work,0,1,0,6144,1,6144);
    release(state,gate); const auto first = waitLow(item,handle,1); need(first.logicalRevision == 1 && item.cache.telemetry().copy.copySubmissions == 1,"all-zero pump publishes realcompletedN1 with no new work");
    auto next = frameSource(96,702,true); const auto oldCpu = item.cache.telemetry().cpuBytes;
    state.gates[gate].value = 2; ok(item.cache.copyQueueForTesting()->Wait(state.gates[gate].fence.Get(),2),"holdN2 COPY before its admission");
    need(item.cache.update(handle,lowSource(next,7001,2)) == GeometryCacheCheck::Accepted && item.cache.telemetry().cpuBytes > oldCpu,"accept same-count changedN2 independently of publishedN1");
    checked(item.cache.pumpBounded(0,8192,work)); receipt(work,0,0,0,0,0,0); checked(item.cache.pumpBounded(1,0,work)); receipt(work,0,0,0,0,0,0);
    NativeGeometryCacheView current,missing;
    need(item.cache.latest(handle,current) == GeometryCacheCheck::Ready && current.logicalRevision == 1 && item.cache.exact(handle,2,missing) == GeometryCacheCheck::PendingCopy && !missing.geometry.vertexBuffer,
        "request for exactN2 never falls back to already publishedN1");
    checked(item.cache.pumpBounded(1,8192,work)); receipt(work,0,1,0,6144,1,6144); release(state,gate); const auto ready = waitLow(item,handle,2);
    need(ready.geometry.ticket.serial != first.geometry.ticket.serial && item.cache.telemetry().copy.copySubmissions == 2,"actual new immutable geometry publication advances physical ticket");
    auto& read = recordRead(state,next,nullptr,&item,&ready); verifyRead(state,read);
    return "{\"name\":\"zero_caps_publish_and_exact_versions\",\"completed\":true,\"copy_jobs\":2,\"byte_pairs\":1,\"zero_jobs_or_bytes_no_enqueue\":true,\"zero_pump_publishes_completed\":true,\"n1_kept_while_n2_pending\":true,\"no_old_version_fallback\":true,\"same_count_new_bytes_verified\":true}";
}
GeometryCacheCheck lowFrame(LowCase& item, std::uint32_t frame, unsigned jobs, std::uint64_t bytes)
{
    GeometryFrameBudgetPermit permit; const auto decision = item.frames.consume(epoch,item.consumer.identity,frame,jobs,bytes,permit);
    need(decision == GeometryFrameBudgetCheck::Ready || decision == GeometryFrameBudgetCheck::PollOnly,"actual portable caller permit accepts only scoped fresh or passive frame");
    NativeGeometryCachePumpReceipt work; const auto result = item.cache.pumpBounded(permit.maximumJobs,permit.maximumPayloadBytes,work);
    if (decision == GeometryFrameBudgetCheck::Ready) item.lastFrameWork = work; return result;
}
std::string queuedRecovery(FrameState& state)
{
    auto& item = lowCase(state); const auto a = registered(item,7101),b = registered(item,7102); const auto gate = gateQueue(state,item.cache.copyQueueForTesting());
    need(item.cache.update(a,lowSource(state.six,7101,1)) == GeometryCacheCheck::Accepted && item.cache.update(b,lowSource(state.four,7102,1)) == GeometryCacheCheck::Accepted,"two bounded CPU snapshots precede safe partial allocation failure");
    item.cache.failAdmissionForTesting(1,E_OUTOFMEMORY);
    need(lowFrame(item,20,2,16384) == GeometryCacheCheck::AllocationFailure && item.cache.lastError() == E_OUTOFMEMORY,"existing pre-enqueue test hook fails second admission after first real owned staging");
    receipt(item.lastFrameWork,0,1,0,6144,0,0); const auto failed = item.cache.telemetry();
    need(!failed.poisoned && failed.copy.queuedJobs == 1 && failed.copy.copySubmissions == 0 && failed.pendingJobs == 1,"ordinary failure preserves staged queued prefix plus second CPU payload");
    const auto partial = item.lastFrameWork; checked(lowFrame(item,20,8,65536)); need(sameReceipt(item.lastFrameWork,partial),"same frame cannot refund partial admission charge");
    NativeGeometryCachePumpReceipt work;
    for (unsigned choice = 0; choice < 4; ++choice)
    { checked(item.cache.pumpBounded(choice < 2 ? 0u : 2u,choice == 1 ? 8192ull : choice == 3 ? 4096ull : 0ull,work)); receipt(work,0,0,0,0,0,0); }
    checked(lowFrame(item,21,2,4096)); receipt(item.lastFrameWork,0,0,0,0,0,0);
    need(item.cache.telemetry().copy.queuedJobs == 1 && item.cache.telemetry().pendingJobs == 1 && item.cache.telemetry().copy.copySubmissions == 0,
        "unaffordable6KiB queued prefix cannot be bypassed by new fitting4KiB work");
    checked(lowFrame(item,22,2,8192)); receipt(item.lastFrameWork,1,0,6144,0,1,6144);
    need(item.cache.telemetry().copy.copySubmissions == 1 && item.cache.telemetry().pendingJobs == 1,"recovered prefix consumes budget before fresh staging");
    const auto recovered = item.lastFrameWork; checked(lowFrame(item,22,8,65536)); need(sameReceipt(recovered,item.lastFrameWork) && item.cache.telemetry().copy.copySubmissions == 1,"same frame larger cap cannot submit remaining payload");
    checked(lowFrame(item,23,2,8192)); receipt(item.lastFrameWork,0,1,0,4096,1,4096); release(state,gate);
    const auto av = waitLow(item,a,1),bv = waitLow(item,b,1); auto& ar = recordRead(state,state.six,nullptr,&item,&av); verifyRead(state,ar); auto& br = recordRead(state,state.four,nullptr,&item,&bv); verifyRead(state,br);
    need(item.cache.telemetry().copy.copySubmissions == 2,"both exact payloads submit once despite partial failure and repeated probes");
    return "{\"name\":\"queued_recovery_counts_bytes_and_frames\",\"completed\":true,\"copy_jobs\":2,\"byte_pairs\":2,\"safe_pre_enqueue_failure\":true,\"partial_charge_jobs\":1,\"partial_charge_bytes\":6144,\"failure_refund_forbidden\":true,\"zero_and_low_cap_do_not_submit\":true,\"queued_prefix_before_new_work\":true,\"recovered_bytes\":6144,\"fresh_bytes_later\":4096,\"same_frame_raise_forbidden\":true}";
}
std::string retainedClose(FrameState& state)
{
    auto& hot = packet(state,state.six,GrassGeometryFamily::Simple); waitPacket(hot); const auto copies = state.service.telemetry().cache.copy.copySubmissions;
    state.fixture.blockConsumer(2); auto& read = recordRead(state,state.six,&hot); need(read.downstream->GetCompletedValue() == 0,"actual downstream DIRECT read remains behind fresh test gate");
    read.packetBinding = {}; need(hot.closeNonBlocking() == S_OK && state.service.telemetry().activePackets == 0 && state.service.telemetry().bindingBorrows == 0,"release idle packet and binding while registered sealed DIRECT requirement remains");
    for (unsigned n = 0; n < 3; ++n) need(state.service.closeNonBlocking() == S_FALSE && state.service.telemetry().cache.copy.residentDestinationBytes >= 2*65536 && read.downstream->GetCompletedValue() == 0,
        "actual sealed debt alone keeps physical DEFAULT geometry and service close pending");
    need(state.service.advanceFrame(0,0,0) == E_ABORT && state.service.telemetry().cache.copy.copySubmissions == copies,"closing refuses new frame work without spending COPY quota");
    state.fixture.releaseConsumer(); verifyRead(state,read); const auto start = GetTickCount64();
    for (;;)
    { const auto hr = state.service.closeNonBlocking(); if (hr == S_OK) break; need(hr == S_FALSE,"normal service retirement status"); if (GetTickCount64()-start >= 5000) throw std::runtime_error("frame DIRECT service close timeout"); Sleep(1); }
    auto& unused = lowCase(state); const auto handle = registered(unused,7201); const auto unusedGate = gateQueue(state,unused.cache.copyQueueForTesting());
    need(unused.cache.update(handle,lowSource(state.six,7201,1)) == GeometryCacheCheck::Accepted,"unused close owns CPU payload only");
    need(unused.cache.telemetry().cpuBytes > 0 && unused.cache.telemetry().copy.copySubmissions == 0 && unused.cache.telemetry().copy.residentDestinationBytes == 0,"CPU admission has not allocated or submitted GPU geometry");
    need(unused.cache.closeNonBlocking() == S_OK && unused.cache.telemetry().cpuBytes == 0 && unused.cache.telemetry().copy.copySubmissions == 0,"never-submitted close cancels CPU ownership without default pump or COPY");
    release(state,unusedGate);
    return "{\"name\":\"sealed_direct_and_unused_cpu_close\",\"completed\":true,\"byte_pairs\":1,\"additional_copy_jobs\":0,\"parent_close_i32\":[1,1,1],\"active_packets_while_pending\":0,\"binding_borrows_while_pending\":0,\"test_tail_before\":0,\"test_tail_after\":1,\"sealed_debt_retains_default\":true,\"closing_admission_denied\":true,\"never_submitted_cpu_released\":true}";
}
struct FrameDiagnostics
{
    std::uint64_t warnings = 0,errors = 0,corruptions = 0,discarded = 0; std::vector<std::string> messages;
    std::string json() const
    {
        std::ostringstream out; out << "{\"warnings\":" << warnings << ",\"errors\":" << errors << ",\"corruptions\":" << corruptions << ",\"discarded\":" << discarded << ",\"messages\":[";
        for (std::size_t n = 0; n < messages.size(); ++n) { if (n) out << ','; out << messages[n]; } out << "]}"; return out.str();
    }
};
void frameDiagnostics(ID3D12InfoQueue* info, FrameDiagnostics& all)
{
    const auto count = info->GetNumStoredMessages(); all.discarded = info->GetNumMessagesDiscardedByMessageCountLimit(); need(count <= 8192 && !all.discarded,"full bounded diagnostics retained through complete cache cleanup");
    for (UINT64 n = 0; n < count; ++n)
    {
        SIZE_T size = 0; if (FAILED(info->GetMessage(n,nullptr,&size)) || size < sizeof(D3D12_MESSAGE) || size > 65536) throw std::runtime_error("invalid frame diagnostic size");
        std::vector<std::uint8_t> bytes(size); auto* message = reinterpret_cast<D3D12_MESSAGE*>(bytes.data()); if (FAILED(info->GetMessage(n,message,&size))) throw std::runtime_error("frame diagnostic read failed");
        std::ostringstream row; row << "{\"id\":" << static_cast<unsigned>(message->ID) << ",\"severity\":" << static_cast<unsigned>(message->Severity) << ",\"category\":" << static_cast<unsigned>(message->Category) <<
            ",\"description\":" << quote(message->pDescription ? message->pDescription : "") << '}'; all.messages.push_back(row.str());
        all.warnings += message->Severity == D3D12_MESSAGE_SEVERITY_WARNING; all.errors += message->Severity == D3D12_MESSAGE_SEVERITY_ERROR; all.corruptions += message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION;
    }
    need(!all.warnings && !all.errors && !all.corruptions,"no warning allowance for COPY-only geometry frame fixture"); info->ClearStoredMessages(); need(info->GetNumStoredMessages() == 0,"clear only after full raw serialization and zero-diagnostic validation");
}
}
int main(int argc, char** argv)
{
    std::filesystem::path output; bool gbv = false;
    for (int n = 1; n < argc; ++n) { const std::string arg = argv[n]; if (arg == "--output" && n+1 < argc) output = std::filesystem::u8path(argv[++n]); else if (arg == "--gpu-validation") gbv = true; else return 2; }
    if (output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string status = "FAIL",failure,adapter; int code = 1; unsigned pairs = 0; bool cleanup = false,terminalSkipped = false; std::vector<std::string> families; FrameDiagnostics debug;
    try
    {
        FrameOwner owner; auto& state = owner.get();
        if (!state.fixture.initialize(gbv,adapter)) { status = "NOT_RUN"; code = 77; failure = "Hardware/debug/validation unavailable"; }
        else
        {
            bool diagnosticsAttempted = false;
            try
            {
                state.six = frameSource(96,701); state.four = frameSource(64,702); need(payload(state.six) == 6144 && payload(state.four) == 4096,"actual current vertex layout and R32-index ranges produce exact6KiB+4KiB payloads");
                families.push_back(externalFrames(state)); families.push_back(zeroCapsAndExact(state)); families.push_back(queuedRecovery(state)); families.push_back(retainedClose(state)); pairs = state.bytePairs;
                need(pairs == 6,"six actual whole-buffer vertex/index byte pairs completed without any raster"); cleanup = state.close(); need(cleanup && !state.terminal(),"all geometry parents packet bindings and actual reads retire before diagnostics");
                diagnosticsAttempted = true; frameDiagnostics(state.fixture.info(),debug); status = "PASS"; code = 0;
            }
            catch (...)
            {
                pairs = state.bytePairs; const bool before = state.terminal(); cleanup = !before && state.close(); const bool terminal = before || !cleanup || state.terminal(); terminalSkipped = terminal;
                if (terminal) owner.quarantine(); else if (!diagnosticsAttempted) { try { frameDiagnostics(state.fixture.info(),debug); } catch (...) {} } throw;
            }
        }
    }
    catch (const std::exception& error) { failure = error.what(); }
    std::ostringstream rows; for (std::size_t n = 0; n < families.size(); ++n) { if (n) rows << ','; rows << families[n]; }
    const auto report = "{\"schema\":\"firedodo-native-geometry-frame-gpu-v1\",\"status\":"+quote(status)+",\"adapter\":"+quote(adapter)+",\"checks\":"+std::to_string(checks)+",\"gpu_validation\":"+(gbv ? "true" : "false")+
        ",\"failure\":"+quote(failure)+",\"process_id\":"+std::to_string(GetCurrentProcessId())+",\"viewer_contact\":false,\"normal_viewer_activation\":false,\"baseline_entry_executed\":false,\"raster_records\":0,\"expected_warnings\":0,\"completed_families\":"+std::to_string(families.size())+
        ",\"whole_buffer_byte_pairs\":"+std::to_string(pairs)+",\"cleanup_complete\":"+(cleanup ? "true" : "false")+",\"terminal_failure_diagnostics_skipped\":"+(terminalSkipped ? "true" : "false")+",\"families\":["+rows.str()+"],\"debug\":"+debug.json()+"}\n";
    try { writeNew(output,report); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } std::cout << report; return code;
}
