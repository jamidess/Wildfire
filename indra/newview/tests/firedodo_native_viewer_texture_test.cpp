// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Headless viewer-texture cache -> actual GrassRenderer shader consumer.
// Shares the bounded fixture pattern of the first COPY test, not its main.
// CPU waits are bounded test-oracle drains, never normal streaming operations.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include "../firedodo_native_copy_queue.h"
#include "../firedodo_render_backend.h"
#include "../firedodo_native_copy_texture_cache.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_cloud_readback.h"

namespace
{
using namespace firedodo_native;
template<class T> using Com = Microsoft::WRL::ComPtr<T>;
unsigned checks = 0;
void need(bool value, const char* message)
{
    ++checks;
    if (!value) throw std::runtime_error(message);
}
void ok(HRESULT hr, const char* message) { need(SUCCEEDED(hr), message); }
std::string quote(const std::string& text)
{
    std::ostringstream out;
    out << '"';
    for (unsigned char c : text)
    {
        if (c == '"' || c == '\\') out << '\\' << c;
        else if (c == '\n') out << "\\n";
        else if (c == '\r') out << "\\r";
        else if (c == '\t') out << "\\t";
        else if (c < 32) out << '?';
        else out << c;
    }
    out << '"';
    return out.str();
}
void writeNew(const std::filesystem::path& path, const std::string& text)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Report must be a new file");
    DWORD written = 0;
    const bool success = text.size() <= MAXDWORD && WriteFile(file, text.data(),
        static_cast<DWORD>(text.size()), &written, nullptr) && written == text.size();
    CloseHandle(file);
    if (!success) throw std::runtime_error("Report write failed");
}
bool waitFence(ID3D12Fence* fence, UINT64 value, DWORD timeout = 5000)
{
    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < timeout)
    {
        const UINT64 completed = fence->GetCompletedValue();
        if (completed == UINT64_MAX) return false;
        if (completed >= value) return true;
        Sleep(1);
    }
    return false;
}

struct Readback
{
    Com<ID3D12Resource> resource;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints;
    UINT64 bytes = 0;
};

// Keep every recorded/submitted DIRECT owner until an actual test-tail fence.
// On an unprovable failure the whole owner is retained to process exit.
class Fixture
{
    struct State
    {
        Com<ID3D12Device> device;
        Com<ID3D12InfoQueue> info;
        Com<ID3D12CommandQueue> direct;
        Com<ID3D12Fence> consumerFence, gate, drainFence;
        UINT64 drainValue = 0, gateValue = 1;
        bool needsDrain = false;
        std::vector<Com<ID3D12Resource>> resources;
        std::vector<Com<ID3D12CommandAllocator>> allocators;
        std::vector<Com<ID3D12GraphicsCommandList>> lists;
    };
    std::unique_ptr<State> state = std::make_unique<State>();
public:
    ~Fixture()
    {
        if (!state || !state->needsDrain) return;
        if (state->gate) state->gate->Signal(state->gateValue);
        if (!drain()) (void)state.release();
    }
    ID3D12Device* device() const { return state->device.Get(); }
    ID3D12CommandQueue* direct() const { return state->direct.Get(); }
    ID3D12Fence* consumerFence() const { return state->consumerFence.Get(); }
    ID3D12InfoQueue* info() const { return state->info.Get(); }
    bool initialize(bool gpuValidation, std::string& adapterName)
    {
        Com<ID3D12Debug> debug;
        if (FAILED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) return false;
        debug->EnableDebugLayer();
        if (gpuValidation)
        {
            Com<ID3D12Debug1> validation;
            if (FAILED(debug.As(&validation))) return false;
            validation->SetEnableGPUBasedValidation(TRUE);
            validation->SetEnableSynchronizedCommandQueueValidation(TRUE);
        }
        Com<IDXGIFactory6> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
        for (UINT index = 0;; ++index)
        {
            Com<IDXGIAdapter1> adapter;
            const HRESULT found = factory->EnumAdapterByGpuPreference(index,
                DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter));
            if (found == DXGI_ERROR_NOT_FOUND) break;
            if (FAILED(found)) return false;
            DXGI_ADAPTER_DESC1 desc{};
            if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
            if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                IID_PPV_ARGS(&state->device))))
            {
                const int bytes = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1,
                    nullptr, 0, nullptr, nullptr);
                if (bytes > 1)
                {
                    std::vector<char> text(static_cast<std::size_t>(bytes));
                    WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, text.data(), bytes, nullptr, nullptr);
                    adapterName = text.data();
                }
                break;
            }
        }
        if (!state->device || FAILED(state->device.As(&state->info))) return false;
        ok(state->info->SetMessageCountLimit(8192), "InfoQueue capacity");
        D3D12_COMMAND_QUEUE_DESC desc{};
        desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        ok(device()->CreateCommandQueue(&desc, IID_PPV_ARGS(&state->direct)), "DIRECT queue");
        ok(device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state->consumerFence)), "consumer fence");
        ok(device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state->gate)), "delay gate");
        ok(device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state->drainFence)), "test drain fence");
        need(direct()->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT, "DIRECT queue type");
        return true;
    }
    void markExternalExecutionPossible() noexcept { state->needsDrain=true; }
    bool releaseGateNoThrow() noexcept { return !state->gate || SUCCEEDED(state->gate->Signal(state->gateValue)); }
    void blockConsumer(UINT64 value=1)
    {
        state->gateValue=(std::max)(state->gateValue,value);
        state->needsDrain = true;
        ok(direct()->Wait(state->gate.Get(), value), "queue delayed consumer");
    }
    void releaseConsumer() { ok(state->gate->Signal(state->gateValue), "release test-only gate"); }
    bool drain()
    {
        if (!state->needsDrain) return true;
        if (!state->direct || !state->drainFence ||
            FAILED(direct()->Signal(state->drainFence.Get(), ++state->drainValue)) ||
            !waitFence(state->drainFence.Get(), state->drainValue)) return false;
        state->needsDrain = false;
        return true;
    }
    Readback copyTexture(ID3D12Resource* texture)
    {
        need(texture != nullptr, "readback source");
        const auto desc = texture->GetDesc();
        Readback out;
        out.footprints.resize(desc.MipLevels);
        device()->GetCopyableFootprints(&desc, 0, desc.MipLevels, 0,
            out.footprints.data(), nullptr, nullptr, &out.bytes);
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width = out.bytes;
        buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
        buffer.SampleDesc.Count = 1;
        buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ok(device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&out.resource)), "readback allocation");
        Com<ID3D12CommandAllocator> allocator;
        Com<ID3D12GraphicsCommandList> list;
        ok(device()->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&allocator)), "consumer allocator");
        ok(device()->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(),
            nullptr, IID_PPV_ARGS(&list)), "consumer list");
        // This immutable read-only resource is COMMON after COPY completion;
        // COPY_SOURCE is implicitly promoted and decays at execution end.
        for (UINT level = 0; level < desc.MipLevels; ++level)
        {
            D3D12_TEXTURE_COPY_LOCATION from{}, to{};
            from.pResource = texture;
            from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            from.SubresourceIndex = level;
            to.pResource = out.resource.Get();
            to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            to.PlacedFootprint = out.footprints[level];
            list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        }
        ok(list->Close(), "close consumer list");
        state->resources.push_back(out.resource);
        state->allocators.push_back(allocator);
        state->lists.push_back(list);
        state->needsDrain = true;
        ID3D12CommandList* lists[] = {list.Get()};
        direct()->ExecuteCommandLists(1, lists);
        return out;
    }
    void checkPixels(const Readback& readback, const SkyTextureSnapshot& expected)
    {
        need(readback.footprints.size() == expected.mips.size(), "all mip footprints");
        void* memory = nullptr;
        D3D12_RANGE range{0, static_cast<SIZE_T>(readback.bytes)};
        ok(readback.resource->Map(0, &range, &memory), "map completed readback");
        bool same = true;
        const unsigned pixelBytes = expected.format == SkyTextureFormat::LinearRGBA32F ? 16u : 4u;
        for (std::size_t level = 0; level < expected.mips.size(); ++level)
        {
            const auto& mip = expected.mips[level];
            const auto& footprint = readback.footprints[level];
            for (unsigned y = 0; y < mip.height; ++y)
            {
                const auto* row = static_cast<const std::uint8_t*>(memory) + footprint.Offset +
                    static_cast<std::size_t>(y) * footprint.Footprint.RowPitch;
                same = same && std::memcmp(row, mip.bytes.data() +
                    static_cast<std::size_t>(y) * mip.width * pixelBytes,
                    static_cast<std::size_t>(mip.width) * pixelBytes) == 0;
            }
        }
        D3D12_RANGE empty{0, 0};
        readback.resource->Unmap(0, &empty);
        need(same, "byte-exact all-mip content after COPY -> DIRECT");
    }
};

struct TestState
{
    Fixture fixture;
    ViewerTextureInbox inbox{ViewerTextureInboxLimits{1024,128,8,16,16}};
    NativeCopyTextureCache cache;
    std::vector<std::unique_ptr<GrassRenderer>> renderers;
    std::vector<std::array<CloudReadback,4>> images;
    bool cacheCreated=false;
};

// Preserve readbacks, descriptors and the cache together if any test fails
// after Execute. Unblocking/draining is a bounded fixture operation only.
class TestOwner
{
    std::unique_ptr<TestState> state=std::make_unique<TestState>();
public:
    TestState& get() { return *state; }
    bool close() noexcept
    {
        if(!state) return true;
        if(!state->fixture.releaseGateNoThrow() || !state->fixture.drain()) return false;
        if(!state->cacheCreated) return true;
        const auto start=GetTickCount64();
        for(;;)
        {
            const HRESULT hr=state->cache.closeNonBlocking();
            if(hr==S_OK) { state->cacheCreated=false; return true; }
            if(FAILED(hr) || GetTickCount64()-start>=5000) return false;
            Sleep(1);
        }
    }
    ~TestOwner() { if(!close()) (void)state.release(); }
};

std::vector<std::uint8_t> pixels(std::uint8_t seed)
{
    return {seed,31,255,255, 255,seed,17,255,
            11,255,seed,255, 239,67,seed,255};
}
void publish(TestState& state,std::uint64_t resource,std::uint8_t seed)
{
    auto raw=pixels(seed);
    auto owned=state.inbox.prepareRaw(resource,raw.data(),raw.size(),2,2,4,0);
    need(bool(owned),"owned raw reservation admitted");
    std::fill(raw.begin(),raw.end(),std::uint8_t{0});
    need(state.inbox.publish(std::move(owned)),"GL-success publication of owned bytes");
}
SkyTextureSnapshot waitPublished(TestState& state,std::uint64_t resource,
    std::uint64_t afterRevision=0)
{
    const auto start=GetTickCount64();
    for(;;)
    {
        ok(state.cache.pump(2,2048),"bounded cache pump");
        SkyTextureSnapshot snapshot;
        if(state.cache.published(resource,snapshot) && snapshot.revision>afterRevision)
        {
            need(snapshot.validate()==SkyTextureCheck::Ready,"valid public CPU snapshot");
            return snapshot;
        }
        if(GetTickCount64()-start>=5000) throw std::runtime_error("cache publication timeout");
        Sleep(1);
    }
}
GrassSnapshot mesh(const SkyTextureSnapshot& texture)
{
    std::array<GrassVertex,4> vertices{};
    vertices[0].position={-1,-1,.5f}; vertices[0].uv={-.25f,1.25f};
    vertices[1].position={-1,1,.5f}; vertices[1].uv={-.25f,-.25f};
    vertices[2].position={1,-1,.5f}; vertices[2].uv={1.25f,1.25f};
    vertices[3].position={1,1,.5f}; vertices[3].uv={1.25f,-.25f};
    for(auto& vertex:vertices) { vertex.normal={0,0,1}; vertex.color={128,255,64,255}; }
    const std::array<std::uint32_t,6> indices{0,2,1,2,3,1};
    GrassDrawSource draw;
    draw.resource=91; draw.revision=texture.revision;
    draw.vertices=vertices.data(); draw.vertexCount=vertices.size();
    draw.indices=indices.data(); draw.indexCount=indices.size(); draw.texture=&texture;
    GrassSnapshot result;
    need(result.capture({1,1,91,texture.revision},&draw,1)==GrassCheck::Ready,"owned mesh capture");
    return result;
}
GrassFrameView camera()
{
    GrassFrameView view; view.width=view.height=16;
    GrassDrawMatrices matrix;
    for(unsigned n=0;n<4;++n) matrix.modelViewProjection[n*5]=matrix.modelView[n*5]=1;
    matrix.normalTransform[0]=matrix.normalTransform[5]=matrix.normalTransform[10]=1;
    view.matrices.push_back(matrix); return view;
}
std::size_t recordDraw(TestState& state,const SkyTextureSnapshot& texture,
    TexturedMeshMode mode,bool copy)
{
    auto renderer=std::make_unique<GrassRenderer>();
    const auto source=mesh(texture); const auto view=camera();
    TerrainPipelineConfig config; std::string diagnostics;
    const HRESULT created=renderer->create(state.fixture.device(),state.fixture.direct(),
        config,source,&diagnostics,mode,copy?&state.cache:nullptr);
    if(FAILED(created)) throw std::runtime_error("actual shader pipeline: "+diagnostics);
    need(renderer->copyCache()==(copy?&state.cache:nullptr),"explicit texture upload owner");
    const auto index=state.renderers.size();
    state.renderers.push_back(std::move(renderer));
    state.images.emplace_back();
    auto& consumer=*state.renderers.back(); auto& image=state.images.back();
    ok(consumer.record(source,view),"record actual textured mesh consumer");
    for(unsigned n=0;n<4;++n)
    {
        auto* output=n==3?consumer.depthOutput():consumer.output(n);
        ok(image[n].create(state.fixture.device(),output,view.width,view.height),"create output oracle");
        ok(image[n].record(consumer.readbackCommands(),output),"record output readback");
    }
    return index;
}
void submitDraw(TestState& state,std::size_t index)
{
    state.fixture.markExternalExecutionPossible();
    ok(state.renderers.at(index)->submit(),"actual DIRECT Execute and COPY-lease seal");
}
void compare(TestState& state,std::size_t copy,std::size_t control)
{
    need(state.fixture.drain(),"retire real shader consumers");
    ok(state.renderers[copy]->ready(),"COPY shader renderer ready");
    ok(state.renderers[control]->ready(),"DIRECT upload control ready");
    for(unsigned n=0;n<4;++n)
    {
        bool exact=false;
        ok(state.images[copy][n].comparePixelBits(state.images[control][n],true,exact),"all-pixel comparison");
        need(exact,"COPY/DIRECT rendered MRT/depth pixel bits identical");
    }
    CloudReadbackStats stats;
    ok(state.images[copy][0].inspect(stats),"inspect actual diffuse draw");
    need(stats.finite && stats.nonzeroPixels==256,"shader really samples across full quad");
}
void runCases(TestState& state,std::ostringstream& measurements)
{
    NativeCopyTextureCacheConfig config;
    config.slotCount=1; config.uploadBytes=8192; config.destinationBytes=4*65536;
    config.cpuBytes=512; config.maxEntries=2; config.maxVersions=4;
    need(state.cache.create(state.fixture.device(),state.fixture.direct(),73,state.inbox,config)==S_OK,
        "create real viewer COPY cache");
    state.cacheCreated=true; state.inbox.configure(true,73);
    const auto resource=ViewerTextureInbox::allocateResourceToken();
    SkyTextureSnapshot missing;
    need(!state.cache.published(resource,missing),"unproduced resource is a native miss");
    publish(state,resource,83);
    need(!state.cache.published(resource,missing),"CPU enqueue alone is not publication");
    auto old=waitPublished(state,resource);
    need(old.mips[0].bytes[0]==83,"source mutation after prepare cannot affect COPY snapshot");
    need(state.cache.matchesConsumerQueue(state.fixture.direct()),"actual registered DIRECT queue identity");
    {
        Com<ID3D12CommandQueue> other;
        D3D12_COMMAND_QUEUE_DESC queueDesc{}; queueDesc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
        ok(state.fixture.device()->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&other)),"second DIRECT queue on same device");
        need(!state.cache.matchesConsumerQueue(other.Get()),"queue kind/device do not establish consumer identity");
        GrassRenderer rejected; TerrainPipelineConfig pipeline;
        const auto source=mesh(old);
        need(rejected.create(state.fixture.device(),other.Get(),pipeline,source,nullptr,
            TexturedMeshMode::GrassMask,&state.cache)==E_INVALIDARG,"reject wrong-queue shader consumer before acquire");
        need(state.cache.queue().telemetry().consumerHolds==0,"wrong queue acquires no lease");
    }
    NativeCopyTextureTicket oldTicket; NativeCopyTextureView oldView;
    need(state.cache.view(resource,old.revision,oldTicket,oldView)==S_OK,"exact public mapping");
    // Draw interpretation is independent of physical pixels; preserve wrap and
    // point/linear choices in per-pass descriptors without a GL state query.
    old.u=old.v=SkyTextureWrap::Repeat; old.filter=SkyTextureFilter::Point;
    const auto first=recordDraw(state,old,TexturedMeshMode::GrassMask,true);
    need(state.cache.queue().telemetry().consumerHolds==1,"lease exists before Execute");
    state.fixture.blockConsumer(); submitDraw(state,first);
    const auto control=recordDraw(state,old,TexturedMeshMode::GrassMask,false);
    submitDraw(state,control);
    publish(state,resource,157);
    SkyTextureSnapshot stillOld;
    need(state.cache.published(resource,stillOld) && stillOld.revision==old.revision,
        "pending producer preserves published N");
    auto current=waitPublished(state,resource,old.revision);
    need(current.mips[0].bytes[0]==157,"N+1 owns independent source bytes");
    need(state.cache.queue().telemetry().liveVersions==2,"blocked DIRECT retains old destination after new COPY");
    need(state.cache.queue().telemetry().uploadBytesInUse==0,"COPY staging reusable before DIRECT finishes");
    need(state.cache.queue().ready(oldTicket,oldView)==S_FALSE,"old retired version not republished");
    state.fixture.releaseConsumer(); compare(state,first,control);
    ok(state.cache.pump(0,0),"observe independent consumer retirement");
    need(state.cache.queue().telemetry().liveVersions==1,"old destination reclaimed only after DIRECT");
    unsigned oracles=1;
    for(auto mode:{TexturedMeshMode::GrassMask,TexturedMeshMode::OpaqueSimple,TexturedMeshMode::AlphaMask})
    {
        const auto a=recordDraw(state,current,mode,true);
        const auto b=recordDraw(state,current,mode,false);
        submitDraw(state,a); submitDraw(state,b); compare(state,a,b); ++oracles;
    }
    ok(state.cache.pump(0,0),"observe latest shader consumers");
    const auto resetCopy=recordDraw(state,current,TexturedMeshMode::GrassMask,true);
    const auto resetControl=recordDraw(state,current,TexturedMeshMode::GrassMask,false);
    state.fixture.blockConsumer(2);
    submitDraw(state,resetCopy); submitDraw(state,resetControl);
    state.inbox.configure(false,73); state.inbox.configure(true,73);
    publish(state,resource,219);
    ok(state.cache.pump(2,2048),"reset plus fresh same-token update while DIRECT remains blocked");
    need(state.cache.queue().telemetry().liveVersions>=1,"reset retains old DIRECT resources");
    state.fixture.releaseConsumer(); compare(state,resetCopy,resetControl); ++oracles;
    current=waitPublished(state,resource,current.revision);
    need(current.mips[0].bytes[0]==219,"reenable never loses valid same-token update behind retiring version");
    const auto stagedA=ViewerTextureInbox::allocateResourceToken();
    const auto stagedB=ViewerTextureInbox::allocateResourceToken();
    publish(state,stagedA,59); publish(state,stagedB,61);
    const auto evictionsBefore=state.cache.telemetry().evictions;
    ok(state.cache.pump(2,2048),"two waiting uploads with one physical COPY slot");
    need(state.cache.telemetry().evictions==evictionsBefore+1,
        "slot pressure does not evict an additional valid pending asset");
    (void)waitPublished(state,stagedA); (void)waitPublished(state,stagedB);
    // Churn past BOTH maxEntries and COPY's lifetime identity bound. Fixed GPU
    // slot IDs change logical owners only after all old tickets are retired.
    std::array<std::uint64_t,2> generations{};
    std::uint64_t lastChurn=0;
    SkyTextureSnapshot lastChurnImage;
    for(unsigned n=0;n<12;++n)
    {
        const auto token=ViewerTextureInbox::allocateResourceToken();
        publish(state,token,static_cast<std::uint8_t>(31+n));
        const auto image=waitPublished(state,token);
        NativeCopyTextureTicket ticket; NativeCopyTextureView view;
        need(state.cache.view(token,image.revision,ticket,view)==S_OK,"churn resource published");
        need(ticket.resource>=1 && ticket.resource<=2,"bounded physical GPU identities");
        need(ticket.revision>generations[ticket.resource-1],"physical generation never reused");
        generations[ticket.resource-1]=ticket.revision;
        lastChurn=token; lastChurnImage=image;
    }
    const auto removedCopy=recordDraw(state,lastChurnImage,TexturedMeshMode::GrassMask,true);
    const auto removedControl=recordDraw(state,lastChurnImage,TexturedMeshMode::GrassMask,false);
    state.fixture.blockConsumer(3);
    submitDraw(state,removedCopy); submitDraw(state,removedControl);
    state.inbox.remove(lastChurn);
    ok(state.cache.pump(2,2048),"explicit removal while actual DIRECT read remains blocked");
    state.inbox.configure(false,73); state.inbox.configure(true,73);
    publish(state,lastChurn,233); // Deliberate invalid reuse of a removed lifetime.
    ok(state.cache.pump(2,2048),"Reset cannot weaken explicit-removal tombstone");
    need(!state.cache.published(lastChurn,missing),"removed token cannot resurrect behind old DIRECT work");
    state.fixture.releaseConsumer(); compare(state,removedCopy,removedControl); ++oracles;
    ok(state.cache.pump(2,2048),"reclaim explicit removal after actual completion");
    need(!state.cache.published(lastChurn,missing),"rejected resurrection does not survive as a waiting update");
    const auto canceled=ViewerTextureInbox::allocateResourceToken();
    publish(state,canceled,49); state.inbox.remove(canceled);
    ok(state.cache.pump(2,2048),"remove before staging");
    need(!state.cache.published(canceled,missing),"canceled logical owner never appears");
    const auto budgetA=ViewerTextureInbox::allocateResourceToken();
    const auto budgetB=ViewerTextureInbox::allocateResourceToken();
    publish(state,budgetA,23); publish(state,budgetB,47);
    D3D12_RESOURCE_DESC budgetDesc{};
    budgetDesc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    budgetDesc.Width=budgetDesc.Height=2;
    budgetDesc.DepthOrArraySize=budgetDesc.MipLevels=1;
    budgetDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; budgetDesc.SampleDesc.Count=1;
    UINT64 oneFootprint=0;
    state.fixture.device()->GetCopyableFootprints(&budgetDesc,0,1,0,nullptr,nullptr,nullptr,&oneFootprint);
    need(oneFootprint>=16,"query actual padded footprint budget");
    const auto before=state.cache.queue().telemetry().copySubmissions;
    const auto bytesBefore=state.cache.telemetry().scheduledUploadBytes;
    ok(state.cache.pump(2,oneFootprint),"hard per-frame footprint cap independent of job cap");
    need(state.cache.queue().telemetry().copySubmissions-before==1,"byte cap admits exactly one of two available jobs");
    need(state.cache.telemetry().scheduledUploadBytes-bytesBefore==oneFootprint,"byte budget counts actual padded footprint");
    ok(state.cache.pump(1,2*oneFootprint),"hard per-frame job cap with room for two footprints");
    need(state.cache.telemetry().admittedJobs<=1,"job cap independent of byte allowance");
    const auto raw=pixels(67);
    auto stale=state.inbox.prepareRaw(budgetA,raw.data(),raw.size(),2,2,4,0);
    need(bool(stale),"prepare before disable");
    state.inbox.configure(false,73); state.inbox.configure(true,73);
    need(!state.inbox.publish(std::move(stale)),"disable/re-enable revokes old worker publication");
    ok(state.cache.pump(2,2048),"process reset without stale resurrection");
    need(!state.cache.published(budgetA,missing),"reset revokes old cache publication");
    measurements<<",\"shader_frame_oracles\":"<<oracles
        <<",\"all_mrt_and_depth_pixel_bits_equal\":true"
        <<",\"pending_preserves_previous\":true,\"independent_copy_direct_retention\":true"
        <<",\"logical_resource_churn\":12,\"physical_identity_bound\":2"
        <<",\"cancel_and_reset_checked\":true,\"footprint_frame_budget_checked\":true"
        <<",\"reset_while_direct_pending_checked\":true,\"slot_backpressure_preserves_pending\":true"
        <<",\"explicit_remove_survives_reset_while_direct_pending\":true";
}
unsigned checkDebug(ID3D12InfoQueue* info)
{
    need(info->GetNumMessagesDiscardedByMessageCountLimit()==0,"no discarded validation messages");
    unsigned warnings=0;
    for(UINT64 n=0;n<info->GetNumStoredMessages();++n)
    {
        SIZE_T bytes=0; ok(info->GetMessage(n,nullptr,&bytes),"debug message size");
        std::vector<std::uint8_t> memory(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(memory.data());
        ok(info->GetMessage(n,message,&bytes),"debug message");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION)
            throw std::runtime_error(message->pDescription?message->pDescription:"D3D12 validation error");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING) ++warnings;
    }
    return warnings;
}
}

int main(int argc,char** argv)
{
    std::filesystem::path output; bool gbv=false;
    for(int n=1;n<argc;++n)
    {
        const std::string arg=argv[n];
        if(arg=="--output" && n+1<argc) output=std::filesystem::u8path(argv[++n]);
        else if(arg=="--gpu-validation") gbv=true;
        else return 2;
    }
    if(output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string adapter,failure,status="FAIL"; int code=1; std::ostringstream measurements;
    try
    {
        TestOwner owner; auto& state=owner.get();
        if(!state.fixture.initialize(gbv,adapter)) { status="NOT_RUN"; code=77; failure="Required hardware/debug/validation unavailable"; }
        else
        {
            runCases(state,measurements);
            need(owner.close(),"bounded final fixture retirement");
            const auto warnings=checkDebug(state.fixture.info());
            measurements<<",\"validation_warnings\":"<<warnings;
            status="PASS"; code=0;
        }
    }
    catch(const std::exception& error) { failure=error.what(); }
    const std::string report="{\"schema\":\"firedodo-f1-viewer-textures-gpu-v1\",\"status\":"+quote(status)+
        ",\"adapter\":"+quote(adapter)+",\"checks\":"+std::to_string(checks)+
        ",\"gpu_validation\":"+(gbv?"true":"false")+",\"failure\":"+quote(failure)+
        ",\"scope\":\"Actual viewer COPY cache and native shader consumer components; no viewer launch, GL mip parity or FPS qualification\""+
        measurements.str()+"}\n";
    try { writeNew(output,report); } catch(const std::exception& error) { std::cerr<<error.what()<<'\n'; return 1; }
    std::cout<<report; return code;
}

