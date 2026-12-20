// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Real GrassRenderer/GrassResourceSet geometry branch; no viewer activation.
// The renamed reference main is never called. Test waits are bounded oracles.
#define FIREDODO_GEOMETRY_COPY_TEST_HOOKS
#define main firedodo_grass_geometry_reference_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main
#include "../firedodo_native_grass_copy_geometry.h"

namespace
{
struct IntegratedWarning
{
    unsigned id=0,category=0;
    std::uint64_t count=0;
    std::size_t originalDescriptionBytes=0;
    std::string sample;
    bool truncated=false;
};
struct IntegratedDiagnostics
{
    std::uint64_t stored=0,discarded=0,warnings=0,errors=0,corruptions=0,overflowWarnings=0;
    std::vector<IntegratedWarning> histogram;
    std::string json() const
    {
        std::string out="{\"stored_messages\":"+std::to_string(stored)+",\"discarded_messages\":"+std::to_string(discarded)+
            ",\"warnings\":"+std::to_string(warnings)+",\"errors\":"+std::to_string(errors)+
            ",\"corruptions\":"+std::to_string(corruptions)+",\"histogram_capacity\":64,\"sample_byte_limit\":2048,"
            "\"overflow_warning_count\":"+std::to_string(overflowWarnings)+",\"warning_histogram\":[";
        bool first=true;
        for(const auto& row:histogram)
        {
            if(!first)out+=',';first=false;
            out+="{\"id\":"+std::to_string(row.id)+",\"category\":"+std::to_string(row.category)+
                ",\"count\":"+std::to_string(row.count)+",\"description_bytes\":"+
                std::to_string(row.originalDescriptionBytes)+",\"sample_truncated\":"+(row.truncated?"true":"false")+
                ",\"raw_description_sample\":"+quote(row.sample)+"}";
        }
        return out+"]}";
    }
};
IntegratedDiagnostics collectIntegratedDiagnostics(ID3D12InfoQueue* info)
{
    IntegratedDiagnostics out;
    out.stored=info->GetNumStoredMessages();out.discarded=info->GetNumMessagesDiscardedByMessageCountLimit();
    need(out.stored<=8192,"bounded diagnostic collector never scans an unbounded InfoQueue");
    for(UINT64 index=0;index<out.stored;++index)
    {
        SIZE_T bytes=0;
        ok(info->GetMessage(index,nullptr,&bytes),"query actual InfoQueue message size");
        need(bytes>=sizeof(D3D12_MESSAGE) && bytes<=65536,"bounded actual validation message allocation");
        std::vector<std::uint8_t> data(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());
        ok(info->GetMessage(index,message,&bytes),"read actual InfoQueue message without suppression");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR)++out.errors;
        if(message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION)++out.corruptions;
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING)continue;
        ++out.warnings;const auto id=static_cast<unsigned>(message->ID);
        auto found=std::find_if(out.histogram.begin(),out.histogram.end(),[id](const IntegratedWarning& row){return row.id==id;});
        if(found!=out.histogram.end()){++found->count;continue;}
        if(out.histogram.size()==64){++out.overflowWarnings;continue;}
        IntegratedWarning row;row.id=id;row.category=static_cast<unsigned>(message->Category);row.count=1;
        row.originalDescriptionBytes=message->DescriptionByteLength;
        const auto length=(std::min)(static_cast<std::size_t>(message->DescriptionByteLength),std::size_t(2048));
        if(message->pDescription && length)row.sample.assign(message->pDescription,length);
        if(!row.sample.empty() && row.sample.back()=='\0')row.sample.pop_back();
        row.truncated=static_cast<std::size_t>(message->DescriptionByteLength)>length;
        out.histogram.push_back(std::move(row));
    }
    return out;
}
struct BoundGeometryRead
{
    Com<ID3D12Resource> bytes;
    Com<ID3D12CommandAllocator> allocator;
    Com<ID3D12GraphicsCommandList> list;
    UINT64 vertexBytes=0,indexBytes=0;
};
struct GrassGeometryTestState
{
    // Packet objects outlive renderer bindings, including during normal cleanup.
    std::vector<std::unique_ptr<GrassGeometryCopyPacket>> packets;
    std::vector<std::unique_ptr<NativeCopyGeometryBinding>> bindings;
    std::vector<Com<ID3D12Fence>> copyGates;
    std::vector<std::unique_ptr<BoundGeometryRead>> reads;
    TestState actual;
    bool secondaryDeviceMismatchChecked=false;
};
class GrassGeometryTestOwner
{
    std::unique_ptr<GrassGeometryTestState> state=std::make_unique<GrassGeometryTestState>();
public:
    GrassGeometryTestState& get(){return *state;}
    bool close() noexcept
    {
        if(!state)return true;
        for(auto& gate:state->copyGates)if(FAILED(gate->Signal(1)))return false;
        auto& actual=state->actual;
        if(!actual.fixture.releaseGateNoThrow() || !actual.fixture.drain())return false;
        // Descriptors and their exact physical-view borrows retire before packet close.
        actual.renderers.clear();state->bindings.clear();
        const auto start=GetTickCount64();
        for(auto& packet:state->packets)for(;;)
        {
            const auto hr=packet->closeNonBlocking();
            if(hr==S_OK)break;
            if(FAILED(hr)||GetTickCount64()-start>=5000)return false;
            Sleep(1);
        }
        if(actual.cacheCreated)for(;;)
        {
            const auto hr=actual.cache.closeNonBlocking();
            if(hr==S_OK){actual.cacheCreated=false;break;}
            if(FAILED(hr)||GetTickCount64()-start>=5000)return false;
            Sleep(1);
        }
        return true;
    }
    void quarantine() noexcept {(void)state.release();}
    ~GrassGeometryTestOwner(){if(!close())quarantine();}
};
GrassSnapshot integratedMesh(const SkyTextureSnapshot& texture,std::uint64_t revision,
    bool changed=false,bool changedIndex=false,const GrassIdentity* identityOverride=nullptr)
{
    std::array<GrassVertex,8> vertices{};
    const float x[8]={-.9f,-.9f,-.1f,-.1f,.1f,.1f,.9f,.9f};
    const float y[8]={-.65f,.65f,-.65f,.65f,-.65f,.65f,-.65f,.65f};
    for(std::size_t index=0;index<vertices.size();++index)
    {
        auto& vertex=vertices[index];vertex.position={x[index],y[index],.5f};vertex.normal={0,0,1};
        vertex.uv={(index%4>=2)?1.f:0.f,(index%2)?0.f:1.f};
        vertex.color={128,255,64,255};
        if(changed){vertex.position[1]*=.625f;vertex.color[0]=224;}
    }
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    if(changedIndex)std::swap(indices[0],indices[1]);
    std::array<GrassDrawSource,2> draws{};
    for(std::size_t draw=0;draw<draws.size();++draw)
    {
        auto& source=draws[draw];source.resource=1001+draw;source.revision=revision;
        source.vertices=vertices.data()+draw*4;source.vertexCount=4;
        source.indices=indices.data();source.indexCount=indices.size();source.texture=&texture;
    }
    GrassSnapshot result;
    const GrassIdentity identity=identityOverride?*identityOverride:GrassIdentity{revision,17,991,revision};
    need(result.capture(identity,draws.data(),draws.size())==GrassCheck::Ready,
        "capture actual multi-draw GrassVertex/R32 snapshot");
    const auto expectedVertices=vertices;const auto expectedIndices=result.indices();
    const auto expectedSecondDrawFirstIndex=4u+indices[0];
    std::fill(vertices.begin(),vertices.end(),GrassVertex{});indices.fill(0);
    need(std::memcmp(result.vertices().data(),expectedVertices.data(),sizeof(expectedVertices))==0 &&
        result.indices()==expectedIndices,"owned capture survives destruction or mutation of both caller arrays");
    need(result.draws().size()==2 && result.draws()[1].firstIndex==6 && result.indices()[6]==expectedSecondDrawFirstIndex,
        "second draw uses global captured index tape and nonzero firstIndex");
    return result;
}
GrassFrameView integratedCamera()
{
    auto result=camera();result.matrices.push_back(result.matrices.front());return result;
}
NativeGeometryCopyConfig integratedConfig()
{
    auto config=GrassGeometryCopyPacket::defaultConfig();config.deviceEpoch=801;
    config.slotCount=1;config.uploadBytes=4096;config.destinationBytes=4*65536;config.maxVersions=1;return config;
}
GrassGeometryCopyPacket& newIntegratedPacket(GrassGeometryTestState& state,const GrassSnapshot& source)
{
    auto packet=std::make_unique<GrassGeometryCopyPacket>();auto& result=*packet;
    state.packets.push_back(std::move(packet));auto temporary=source;
    need(result.create(state.actual.fixture.device(),state.actual.fixture.direct(),temporary,integratedConfig())==S_OK,
        "create immutable one-packet geometry owner without submitting COPY");
    temporary.clear();
    need(result.matches(source) && result.telemetry().queuedJobs==1 && result.telemetry().copySubmissions==0,
        "packet owns stable geometry after original snapshot object is cleared");return result;
}
void waitIntegratedPacket(GrassGeometryCopyPacket& packet)
{
    const auto start=GetTickCount64();
    for(;;)
    {
        const auto hr=packet.poll();if(hr==S_OK)return;
        need(hr==E_PENDING,"packet progress is explicit E_PENDING until observed COPY completion");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("geometry packet test-only COPY deadline");
        Sleep(1);
    }
}
void closeIntegratedPacket(GrassGeometryCopyPacket& packet)
{
    const auto start=GetTickCount64();
    for(;;)
    {
        const auto hr=packet.closeNonBlocking();if(hr==S_OK)return;
        need(hr==S_FALSE,"close retains unproven geometry without treating HRESULT success as retirement");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("geometry packet test-only close deadline");
        Sleep(1);
    }
}
void checkIntegratedView(GrassRenderer& renderer,GrassGeometryCopyPacket* expected,const GrassSnapshot& source)
{
    need(renderer.copyGeometry()==expected && renderer.usesCopyGeometry()==(expected!=nullptr),
        "renderer reports explicit selected geometry owner rather than silent upload fallback");
    NativeGeometryCopyView bound,published;
    if(!expected)
    {
        need(renderer.geometryView(bound)==E_UNEXPECTED && !bound.vertexBuffer && !bound.indexBuffer,
            "legacy renderer cannot report an unrelated DEFAULT geometry view");return;
    }
    need(expected->view(source,published)==S_OK && renderer.geometryView(bound)==S_OK,
        "query exact packet publication and renderer's actually bound VBV/IBV");
    D3D12_HEAP_PROPERTIES vertex{},indices{};
    ok(bound.vertexBuffer->GetHeapProperties(&vertex,nullptr),"inspect integrated VB heap");
    ok(bound.indexBuffer->GetHeapProperties(&indices,nullptr),"inspect integrated IB heap");
    need(vertex.Type==D3D12_HEAP_TYPE_DEFAULT && indices.Type==D3D12_HEAP_TYPE_DEFAULT,
        "real renderer uses actual DEFAULT vertex and index resources");
    need(bound.vertexBuffer==published.vertexBuffer && bound.indexBuffer==published.indexBuffer &&
        bound.vertexView.BufferLocation==published.vertexView.BufferLocation &&
        bound.indexView.BufferLocation==published.indexView.BufferLocation &&
        bound.vertexView.BufferLocation==bound.vertexBuffer->GetGPUVirtualAddress() &&
        bound.indexView.BufferLocation==bound.indexBuffer->GetGPUVirtualAddress(),
        "actual IA bindings address this exact packet's DEFAULT buffers");
    need(bound.vertexView.SizeInBytes==source.vertices().size()*sizeof(GrassVertex) &&
        bound.vertexView.StrideInBytes==sizeof(GrassVertex) && bound.indexView.Format==DXGI_FORMAT_R32_UINT &&
        bound.indexView.SizeInBytes==source.indices().size()*sizeof(std::uint32_t),
        "actual IA view sizes and GrassVertex/R32 layout preserve full multi-draw tapes");
}
std::size_t recordIntegrated(GrassGeometryTestState& state,const GrassSnapshot& source,TexturedMeshMode mode,
    GrassGeometryCopyPacket* packet)
{
    auto renderer=std::make_unique<GrassRenderer>();TerrainPipelineConfig config;std::string diagnostics;
    const auto hr=renderer->create(state.actual.fixture.device(),state.actual.fixture.direct(),config,source,
        &diagnostics,mode,&state.actual.cache,packet);
    if(hr!=S_OK)throw std::runtime_error("real integrated renderer creation: "+diagnostics);
    const auto index=state.actual.renderers.size();state.actual.renderers.push_back(std::move(renderer));
    auto& actual=*state.actual.renderers.back();checkIntegratedView(actual,packet,source);
    need(actual.copyCache()==&state.actual.cache,"geometry baseline and COPY branch share exact texture COPY owner");
    need(actual.record(source,integratedCamera())==S_OK,"record actual GrassRenderer path with selected geometry owner");
    state.actual.images.emplace_back();auto& images=state.actual.images.back();
    for(unsigned plane=0;plane<4;++plane)
    {
        auto* output=plane==3?actual.depthOutput():actual.output(plane);
        ok(images[plane].create(state.actual.fixture.device(),output,16,16),"integrated MRT/depth readback allocation");
        ok(images[plane].record(actual.readbackCommands(),output),"append actual MRT/depth readback commands");
    }
    return index;
}
void compareIntegrated(GrassGeometryTestState& state,std::size_t copy,std::size_t legacy)
{
    need(state.actual.fixture.drain(),"bounded actual renderer DIRECT drain");
    need(state.actual.renderers[copy]->ready()==S_OK && state.actual.renderers[legacy]->ready()==S_OK,
        "both actual renderer command and orientation owners have retired");
    for(unsigned plane=0;plane<4;++plane)
    {
        bool identical=false;
        ok(state.actual.images[copy][plane].comparePixelBits(state.actual.images[legacy][plane],true,identical),
            "compare every actual MRT/depth pixel bit");
        need(identical,"COPY geometry and UPLOAD geometry produce identical complete MRT/depth images");
    }
    CloudReadbackStats stats;
    ok(state.actual.images[copy][0].inspect(stats),"inspect actual visible geometry output");
    need(stats.finite && stats.nonzeroPixels>16 && stats.nonzeroPixels<240,
        "parity requires visible multi-draw geometry and untouched background, not two clear images");
}
void pendingCreateAndSourceValidation(GrassGeometryTestState& state,const SkyTextureSnapshot& texture)
{
    const auto source=integratedMesh(texture,1);auto& packet=newIntegratedPacket(state,source);
    Com<ID3D12Fence> gate;
    ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)),"independent packet COPY gate");
    state.copyGates.push_back(gate);
    need(packet.copyQueueForTesting()!=nullptr,"test borrows actual packet COPY queue");
    ok(packet.copyQueueForTesting()->Wait(gate.Get(),1),"hold real packet COPY independently of renderer DIRECT");
    GrassRenderer retry;TerrainPipelineConfig config;NativeGeometryCopyView view;
    const auto wrongIdentity=integratedMesh(texture,2),wrongBytes=integratedMesh(texture,1,true),
        wrongIndices=integratedMesh(texture,1,false,true);
    for(const auto* wrong:{&wrongIdentity,&wrongBytes,&wrongIndices})
        need(retry.create(state.actual.fixture.device(),state.actual.fixture.direct(),config,*wrong,nullptr,
            TexturedMeshMode::GrassMask,&state.actual.cache,&packet)==E_INVALIDARG,
            "wrong original identity or geometry bytes are rejected before any renderer resources are built");
    Com<ID3D12CommandQueue> alternate;D3D12_COMMAND_QUEUE_DESC queueDesc{};queueDesc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    ok(state.actual.fixture.device()->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&alternate)),"alternate actual DIRECT queue");
    need(retry.create(state.actual.fixture.device(),alternate.Get(),config,source,nullptr,
        TexturedMeshMode::GrassMask,nullptr,&packet)==E_INVALIDARG,
        "renderer cannot consume packet on another physical DIRECT queue");
    need(packet.telemetry().copySubmissions==0,"rejected source never submits hidden COPY work");
    for(unsigned attempt=0;attempt<3;++attempt)
    {
        need(retry.create(state.actual.fixture.device(),state.actual.fixture.direct(),config,source,nullptr,
            TexturedMeshMode::GrassMask,&state.actual.cache,&packet)==E_PENDING,
            "actual Renderer.create propagates deterministic COPY pending without installing State");
        need(!retry.usesCopyGeometry() && retry.copyGeometry()==nullptr && retry.geometryView(view)==E_UNEXPECTED &&
            retry.resourceBuilds()==0 && retry.targetGenerations()==0,
            "pending create leaves renderer entirely uncreated and retryable");
    }
    need(packet.telemetry().copySubmissions==1 && packet.telemetry().inFlightCopies==1,
        "repeated actual create retries retain one pending packet rather than reenqueuing geometry");
    ok(gate->Signal(1),"release separate COPY gate");waitIntegratedPacket(packet);
    need(retry.create(state.actual.fixture.device(),state.actual.fixture.direct(),config,source,nullptr,
        TexturedMeshMode::GrassMask,&state.actual.cache,&packet)==S_OK,"same failed-pending renderer object can create after COPY completion");
    checkIntegratedView(retry,&packet,source);
    const auto builds=retry.resourceBuilds();
    for(unsigned field=0;field<3;++field)
    {
        auto identity=source.identity();
        if(field==0)++identity.frame;else if(field==1)++identity.epoch;else ++identity.revision;
        const auto mismatch=integratedMesh(texture,1,false,false,&identity);
        need(sameGrassContent(source,mismatch),"identity-only negative keeps all geometry and draw metadata byte-identical");
        need(retry.record(mismatch,integratedCamera())==E_INVALIDARG && retry.resourceBuilds()==builds && !retry.poisoned(),
            "already-created renderer rejects frame/epoch/revision-only mismatch before resource or command mutation");
    }
    need(retry.record(wrongBytes,integratedCamera())==E_INVALIDARG && retry.resourceBuilds()==builds && !retry.poisoned(),
        "wrong source at record cannot replace original physical geometry or poison an unsubmitted renderer");
    checkIntegratedView(retry,&packet,source);
}
void resourceSetDeviceMismatch(GrassGeometryTestState& state,const SkyTextureSnapshot& texture)
{
    // WARP is used only to obtain a genuinely different COM device identity;
    // every COPY/draw oracle still runs on the selected hardware adapter.
    Com<IDXGIFactory4> factory;Com<IDXGIAdapter> warp;Com<ID3D12Device> other;
    if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) ||
        FAILED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp))) ||
        FAILED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&other))))return;
    Com<IUnknown> hardwareIdentity,otherIdentity;
    ok(state.actual.fixture.device()->QueryInterface(IID_PPV_ARGS(&hardwareIdentity)),"hardware canonical device identity");
    ok(other->QueryInterface(IID_PPV_ARGS(&otherIdentity)),"secondary canonical device identity");
    need(hardwareIdentity.Get()!=otherIdentity.Get(),"negative uses an actual different D3D12 device");
    const auto source=integratedMesh(texture,20);auto& packet=newIntegratedPacket(state,source);waitIntegratedPacket(packet);
    GrassResourceSet resources;
    need(resources.create(other.Get(),source,0,nullptr,&packet)==E_INVALIDARG && !resources.ready(),
        "direct ResourceSet.create refuses DEFAULT views belonging to another actual device");
    state.secondaryDeviceMismatchChecked=true;closeIntegratedPacket(packet);
}
void integratedMrtParity(GrassGeometryTestState& state,const SkyTextureSnapshot& texture)
{
    for(unsigned revision=3;revision<=4;++revision)
    {
        const auto source=integratedMesh(texture,revision,revision==4);auto& packet=newIntegratedPacket(state,source);
        waitIntegratedPacket(packet);
        for(const auto mode:{TexturedMeshMode::GrassMask,TexturedMeshMode::OpaqueSimple})
        {
            const auto copy=recordIntegrated(state,source,mode,&packet),legacy=recordIntegrated(state,source,mode,nullptr);
            submitDraw(state.actual,copy);submitDraw(state.actual,legacy);compareIntegrated(state,copy,legacy);
        }
    }
    bool same=true;
    ok(state.actual.images[0][0].comparePixelBits(state.actual.images[4][0],true,same),"compare distinct immutable geometry revisions");
    need(!same,"two immutable source revisions change actual shader output so revision oracle is nonvacuous");
}
void bindingCancellationAndRendererBorrowClose(GrassGeometryTestState& state,const SkyTextureSnapshot& texture)
{
    const auto source=integratedMesh(texture,5);auto& packet=newIntegratedPacket(state,source);waitIntegratedPacket(packet);
    {
        NativeCopyGeometryBinding binding;
        need(binding.create(packet,source)==S_OK && binding.acquire()==S_OK,"acquire actual geometry binding before any Execute");
        need(packet.telemetry().consumerHolds==1,"real binding reserves one native geometry consumer");
        need(binding.cancelUnsubmitted()==S_OK && packet.telemetry().consumerHolds==0,
            "actual binding cancels unexecuted consumer without poisoning packet");
        need(binding.acquire()==S_OK,"binding can reserve again after safe cancellation");
    }
    need(packet.telemetry().consumerHolds==0 && !packet.poisoned(),"binding destructor cancels an unexecuted reservation");
    const auto copy=recordIntegrated(state,source,TexturedMeshMode::OpaqueSimple,&packet),
        legacy=recordIntegrated(state,source,TexturedMeshMode::OpaqueSimple,nullptr);
    state.actual.fixture.blockConsumer(1);submitDraw(state.actual,copy);submitDraw(state.actual,legacy);
    const auto resident=packet.telemetry().residentDestinationBytes;
    need(packet.closeNonBlocking()==S_FALSE && packet.telemetry().residentDestinationBytes==resident,
        "packet close retains exact resources behind a real blocked GrassRenderer consumer");
    state.actual.fixture.releaseConsumer();compareIntegrated(state,copy,legacy);
    need(packet.closeNonBlocking()==S_FALSE,"completed GPU alone cannot invalidate still-borrowed renderer VB/IB views");
    state.actual.renderers[copy].reset();
    closeIntegratedPacket(packet);
    need(!packet.created() && packet.telemetry().residentDestinationBytes==0,"renderer destruction after retirement releases final packet view borrow");
    need(packet.create(state.actual.fixture.device(),state.actual.fixture.direct(),source,integratedConfig())==E_UNEXPECTED,
        "closed immutable packet can never rearm");
}
BoundGeometryRead& executeBoundGeometryRead(GrassGeometryTestState& state,NativeCopyGeometryBinding& binding)
{
    const auto& view=binding.view();auto owned=std::make_unique<BoundGeometryRead>();auto& read=*owned;
    state.reads.push_back(std::move(owned));auto* device=state.actual.fixture.device();
    read.vertexBytes=view.vertexView.SizeInBytes;read.indexBytes=view.indexView.SizeInBytes;
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=read.vertexBytes+read.indexBytes;
    desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
    ok(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,
        IID_PPV_ARGS(&read.bytes)),"actual geometry-binding readback buffer");
    ok(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&read.allocator)),"binding DIRECT allocator");
    ok(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,read.allocator.Get(),nullptr,
        IID_PPV_ARGS(&read.list)),"binding DIRECT list");
    // COMMON buffers promote to COPY_SOURCE and decay at the Execute boundary.
    // The binding owns use permission; this test consumer owns its read states.
    read.list->CopyBufferRegion(read.bytes.Get(),0,view.vertexBuffer,0,read.vertexBytes);
    read.list->CopyBufferRegion(read.bytes.Get(),read.vertexBytes,view.indexBuffer,0,read.indexBytes);
    ok(read.list->Close(),"close actual bound geometry consumer list");
    binding.executionPossible();state.actual.fixture.markExternalExecutionPossible();
    ID3D12CommandList* lists[]{read.list.Get()};state.actual.fixture.direct()->ExecuteCommandLists(1,lists);return read;
}
void checkBoundGeometryRead(const BoundGeometryRead& read,const GrassSnapshot& expected)
{
    need(read.vertexBytes==expected.vertices().size()*sizeof(GrassVertex) &&
        read.indexBytes==expected.indices().size()*sizeof(std::uint32_t),"binding byte oracle has exact original geometry ranges");
    void* data=nullptr;const D3D12_RANGE range{0,static_cast<SIZE_T>(read.vertexBytes+read.indexBytes)};
    ok(read.bytes->Map(0,&range,&data),"map completed bound geometry byte oracle");
    const bool identical=std::memcmp(data,expected.vertices().data(),static_cast<std::size_t>(read.vertexBytes))==0 &&
        std::memcmp(static_cast<const std::uint8_t*>(data)+read.vertexBytes,expected.indices().data(),
            static_cast<std::size_t>(read.indexBytes))==0;
    const D3D12_RANGE empty{0,0};read.bytes->Unmap(0,&empty);
    need(identical,"actual bound DEFAULT buffers contain byte-exact original multi-draw vertex/index tapes");
}
void bindingFenceClose(GrassGeometryTestState& state,const SkyTextureSnapshot& texture)
{
    const auto source=integratedMesh(texture,6);auto& packet=newIntegratedPacket(state,source);waitIntegratedPacket(packet);
    auto binding=std::make_unique<NativeCopyGeometryBinding>();
    need(binding->create(packet,source)==S_OK && binding->acquire()==S_OK,"acquire true bound consumer before gated DIRECT read");
    state.actual.fixture.blockConsumer(2);auto& read=executeBoundGeometryRead(state,*binding);
    need(binding->sealSubmitted()==S_OK,"seal actual binding only after real DIRECT Execute");binding.reset();
    const auto resident=packet.telemetry().residentDestinationBytes;
    for(unsigned retry=0;retry<3;++retry)
        need(packet.closeNonBlocking()==S_FALSE && packet.telemetry().residentDestinationBytes==resident,
            "without any descriptor borrow, actual DIRECT fence alone retains closing packet across retries");
    state.actual.fixture.releaseConsumer();need(state.actual.fixture.drain(),"release DIRECT read and drain actual tail");
    checkBoundGeometryRead(read,source);closeIntegratedPacket(packet);
}
void bindingUncertainExecute(GrassGeometryTestState& state,const SkyTextureSnapshot& texture)
{
    const auto source=integratedMesh(texture,7);auto& packet=newIntegratedPacket(state,source);waitIntegratedPacket(packet);
    auto binding=std::make_unique<NativeCopyGeometryBinding>();
    need(binding->create(packet,source)==S_OK && binding->acquire()==S_OK,"reserve actual binding before uncertain external Execute");
    auto& read=executeBoundGeometryRead(state,*binding);binding->poison(E_FAIL);
    need(FAILED(binding->cancelUnsubmitted()) && FAILED(binding->sealSubmitted()) && packet.poisoned(),
        "uncertain actual Execute forbids cancellation or manufactured completion");
    state.bindings.push_back(std::move(binding));
    need(FAILED(packet.closeNonBlocking()) && packet.telemetry().liveVersions==1,"poison retains complete packet and dependent owners");
    need(state.actual.fixture.drain(),"test-only tail completes physical uncertain-execution read");checkBoundGeometryRead(read,source);
    need(FAILED(packet.closeNonBlocking()) && packet.telemetry().liveVersions==1,
        "unrelated tail completion never clears packet poison");
}
} // namespace

int main(int argc,char** argv)
{
    std::filesystem::path output;bool gbv=false;
    for(int n=1;n<argc;++n)
    {
        const std::string arg=argv[n];
        if(arg=="--output" && n+1<argc)output=std::filesystem::u8path(argv[++n]);
        else if(arg=="--gpu-validation")gbv=true;else return 2;
    }
    if(output.empty()||std::filesystem::exists(output)||!std::filesystem::is_directory(output.parent_path()))return 2;
    std::string adapter,failure,status="FAIL";unsigned warnings=0;int code=1;bool secondaryDeviceChecked=false;
    IntegratedDiagnostics diagnostics;
    try
    {
        GrassGeometryTestOwner owner;auto& state=owner.get();
        if(!state.actual.fixture.initialize(gbv,adapter))
        {status="NOT_RUN";code=77;failure="Required hardware/debug/validation unavailable";}
        else
        {
            NativeCopyTextureCacheConfig config;config.slotCount=1;config.uploadBytes=8192;
            config.destinationBytes=4*65536;config.cpuBytes=512;config.maxEntries=2;config.maxVersions=4;
            need(state.actual.cache.create(state.actual.fixture.device(),state.actual.fixture.direct(),73,
                state.actual.inbox,config)==S_OK,"create shared actual texture COPY owner for both geometry routes");
            state.actual.cacheCreated=true;state.actual.inbox.configure(true,73);
            const auto token=ViewerTextureInbox::allocateResourceToken();publish(state.actual,token,83);
            const auto texture=waitPublished(state.actual,token);
            pendingCreateAndSourceValidation(state,texture);resourceSetDeviceMismatch(state,texture);integratedMrtParity(state,texture);
            bindingCancellationAndRendererBorrowClose(state,texture);bindingFenceClose(state,texture);
            bindingUncertainExecute(state,texture);
            diagnostics=collectIntegratedDiagnostics(state.actual.fixture.info());
            // Preserve the existing rejection of ERROR/CORRUPTION/discarded
            // messages. This collector adds evidence, not an allowlist.
            warnings=checkDebug(state.actual.fixture.info());
            need(diagnostics.warnings==warnings,"raw warning histogram accounts for every warning");
            secondaryDeviceChecked=state.secondaryDeviceMismatchChecked;
            owner.quarantine();status="PASS";code=0;
        }
    }
    catch(const std::exception& error){failure=error.what();}
    const std::string report="{\"schema\":\"firedodo-f1-grass-geometry-copy-gpu-v1\",\"status\":"+quote(status)+
        ",\"adapter\":"+quote(adapter)+",\"checks\":"+std::to_string(checks)+",\"gpu_validation\":"+(gbv?"true":"false")+
        ",\"failure\":"+quote(failure)+",\"validation_warnings\":"+std::to_string(warnings)+
        ",\"validation_diagnostics\":"+diagnostics.json()+
        ",\"actual_grass_renderer\":"+(code==0?"true":"false")+
        ",\"grass_and_opaque_simple\":"+(code==0?"true":"false")+
        ",\"same_texture_copy_owner_for_both_routes\":"+(code==0?"true":"false")+
        ",\"all_mrt_depth_oracles\":"+(code==0?"5":"0")+
        ",\"exact_default_ia_views\":"+(code==0?"true":"false")+
        ",\"pending_create_retry_single_submission\":"+(code==0?"true":"false")+
        ",\"source_identity_and_full_geometry_bytes_checked\":"+(code==0?"true":"false")+
        ",\"actual_secondary_device_mismatch_checked\":"+(secondaryDeviceChecked?"true":"false")+
        ",\"renderer_and_direct_fence_close_retention\":"+(code==0?"true":"false")+
        ",\"uncertain_binding_execute_quarantined\":"+(code==0?"true":"false")+
        ",\"bridge_or_drawpool_activated\":false,\"viewer_executed\":false,\"performance_qualified\":false,"
        "\"scope\":\"Actual GrassRenderer/GrassResourceSet optional immutable geometry route, GrassMask and OpaqueSimple, same texture COPY path, exact MRT/depth parity and binding lifetimes; no viewer acceptance or submit-failure fault injection\"}\n";
    try{writeNew(output,report);}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
    std::cout<<report;return code;
}
