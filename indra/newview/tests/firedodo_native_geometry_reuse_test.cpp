// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Real cached geometry -> retained Once Job -> GrassRenderer, with independent
// UPLOAD MRT/depth controls. Test gates/drains are not production-path waits.
#define FIREDODO_GEOMETRY_COPY_TEST_HOOKS
#define FIREDODO_GEOMETRY_CACHE_TEST_HOOKS
#define main firedodo_geometry_reuse_texture_reference_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main
#include "../firedodo_native_retained_once_renderer.h"

namespace
{
struct ReuseEvidence
{
    unsigned acceptedJobs=0,completedJobs=0,pixelPairs=0,bytePairs=0;
    std::uint64_t unchangedCopiesBefore=0,unchangedCopiesAfter=0,vertexCopiesAfter=0,indexCopiesAfter=0;
    bool cancelledCopyRetained=false,cancelledExactRetry=false;
} reuseEvidence;
struct ReuseDebug
{
    std::uint64_t errors=0,corruptions=0,discarded=0;
    std::vector<std::pair<unsigned,std::uint64_t>> warningIds;
    std::string json() const
    {
        std::string value="{\"errors\":"+std::to_string(errors)+",\"corruptions\":"+std::to_string(corruptions)+
            ",\"discarded\":"+std::to_string(discarded)+",\"warning_ids\":[";
        bool first=true;for(const auto& row:warningIds)
        {if(!first)value+=',';first=false;value+="{\"id\":"+std::to_string(row.first)+",\"count\":"+std::to_string(row.second)+"}";}
        return value+"]}";
    }
} reuseDebug;
void collectReuseDebug(ID3D12InfoQueue* info)
{
    reuseDebug.discarded=info->GetNumMessagesDiscardedByMessageCountLimit();
    need(info->GetNumStoredMessages()<=8192,"bounded geometry reuse diagnostic messages");
    for(UINT64 index=0;index<info->GetNumStoredMessages();++index)
    {
        SIZE_T bytes=0;need(SUCCEEDED(info->GetMessage(index,nullptr,&bytes)) && bytes>=sizeof(D3D12_MESSAGE) && bytes<=65536,"bounded debug message bytes");
        std::vector<std::uint8_t> memory(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(memory.data());
        need(info->GetMessage(index,message,&bytes)==S_OK,"read actual debug message");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR)++reuseDebug.errors;
        if(message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION)++reuseDebug.corruptions;
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING)
        {
            const auto id=static_cast<unsigned>(message->ID);
            const auto found=std::find_if(reuseDebug.warningIds.begin(),reuseDebug.warningIds.end(),[id](const auto& row){return row.first==id;});
            if(found==reuseDebug.warningIds.end())reuseDebug.warningIds.emplace_back(id,1);else ++found->second;
        }
    }
    need(!reuseDebug.errors && !reuseDebug.corruptions && !reuseDebug.discarded,"no D3D errors corruption or discarded diagnostic messages");
}
struct GeometryReadback
{
    Com<ID3D12Resource> bytes;
    Com<ID3D12CommandAllocator> allocator;
    Com<ID3D12GraphicsCommandList> list;
    NativeCopyGeometryBinding binding;
    UINT64 vertexBytes=0,indexBytes=0;
};
struct ReuseState
{
    TestState actual;
    GrassGeometryCache service;
    std::vector<std::unique_ptr<RetainedGrassOnceJob>> jobs;
    std::vector<std::unique_ptr<GrassGeometryCopyPacket>> packets;
    std::vector<std::unique_ptr<NativeCopyGeometryBinding>> bindings;
    std::vector<GeometryReadback> bytes;
    std::vector<Com<ID3D12Fence>> copyGates;
    bool serviceCreated=false;
};
class ReuseOwner
{
    std::unique_ptr<ReuseState> m=std::make_unique<ReuseState>();
public:
    ReuseState& get(){return *m;}
    bool close() noexcept
    {
        if(!m)return true;
        for(auto& gate:m->copyGates)if(FAILED(gate->Signal(1)))return false;
        if(!m->actual.fixture.releaseGateNoThrow() || !m->actual.fixture.drain())return false;
        m->actual.renderers.clear();m->bindings.clear();m->bytes.clear();
        const auto start=GetTickCount64();
        const auto closeOne=[&](auto& owner) {
            for(;;)
            {
                const auto hr=owner.closeNonBlocking();if(hr==S_OK)return true;
                if(FAILED(hr) || GetTickCount64()-start>=5000)return false;
                Sleep(1);
            }
        };
        for(auto& job:m->jobs)if(!closeOne(*job))return false;
        for(auto& packet:m->packets)if(!closeOne(*packet))return false;
        if(m->serviceCreated && !closeOne(m->service))return false;
        m->serviceCreated=false;
        if(m->actual.cacheCreated && !closeOne(m->actual.cache))return false;
        m->actual.cacheCreated=false;return true;
    }
    ~ReuseOwner(){if(!close())(void)m.release();}
};
GrassSnapshot reuseMesh(const SkyTextureSnapshot& texture,std::uint64_t frame,unsigned mutation=0)
{
    std::array<GrassVertex,4> vertices{};
    vertices[0].position={-.9f,-.65f,.5f};vertices[1].position={-.9f,.65f,.5f};
    vertices[2].position={.9f,-.65f,.5f};vertices[3].position={.9f,.65f,.5f};
    for(std::size_t n=0;n<vertices.size();++n)
    {
        auto& vertex=vertices[n];vertex.normal={0,0,1};vertex.color={128,255,64,255};
        vertex.uv={(n>=2)?1.f:0.f,(n%2)?0.f:1.f};
        if(mutation)vertex.position[0]*=.75f;
    }
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    if(mutation==2)indices={2,3,1,0,2,1};
    GrassDrawSource draw;draw.resource=91;draw.revision=frame;
    draw.vertices=vertices.data();draw.vertexCount=vertices.size();draw.indices=indices.data();draw.indexCount=indices.size();draw.texture=&texture;
    GrassSnapshot snapshot;
    need(snapshot.capture({frame,17,991,frame},&draw,1)==GrassCheck::Ready,"owned diagnostic mesh capture");
    return snapshot;
}
RetainedOnceKey reuseKey(std::uint64_t request,NativeOnceKind kind=NativeOnceKind::Simple)
{ return {request,991,73,kind}; }
RetainedGrassOnceJob& acceptJob(ReuseState& state,const GrassSnapshot& source,const GrassFrameView& view,std::uint64_t request)
{
    auto owner=std::make_unique<RetainedGrassOnceJob>();auto& job=*owner;state.jobs.push_back(std::move(owner));
    need(job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,
        reuseKey(request),40,41,160,1,source,view,nullptr,&state.service)==S_OK,
        "actual retained Job accepts explicit persistent geometry service");
    need(job.request() && job.request()->geometry()->usesCache(),"actual request selects cached packet path");
    ++reuseEvidence.acceptedJobs;
    return job;
}
void finishJob(ReuseState& state,RetainedGrassOnceJob& job)
{
    const auto start=GetTickCount64();
    for(;;)
    {
        state.actual.fixture.markExternalExecutionPossible();const auto result=job.poll(job.key(),73,42);
        if(result==NativeOnceResult::Submitted)break;
        need(result==NativeOnceResult::Pending,"cached Job makes bounded nonblocking progress");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("cached Job test deadline");
        Sleep(1);
    }
    need(job.renderer() && job.renderer()->usesCopyGeometry() && job.stats().passed && job.stats().readbacksVerified,
        "real cached DEFAULT geometry is consumed and all requested Job readbacks pass");
    ++reuseEvidence.completedJobs;
}
std::size_t recordUploadControl(ReuseState& state,const GrassSnapshot& source,const GrassFrameView& view)
{
    auto owner=std::make_unique<GrassRenderer>();TerrainPipelineConfig config;std::string diagnostics;
    need(owner->create(state.actual.fixture.device(),state.actual.fixture.direct(),config,source,&diagnostics,
        TexturedMeshMode::OpaqueSimple)==S_OK,"create independent UPLOAD geometry/texture control");
    need(!owner->usesCopyGeometry(),"control really uses the independent UPLOAD geometry path");
    const auto index=state.actual.renderers.size();state.actual.renderers.push_back(std::move(owner));state.actual.images.emplace_back();
    auto& renderer=*state.actual.renderers.back();auto& images=state.actual.images.back();
    need(renderer.record(source,view)==S_OK,"record independent UPLOAD control");
    for(unsigned plane=0;plane<4;++plane)
    {
        auto* output=plane==3?renderer.depthOutput():renderer.output(plane);
        need(images[plane].create(state.actual.fixture.device(),output,view.width,view.height)==S_OK,"allocate bounded control readback");
        need(images[plane].record(renderer.readbackCommands(),output)==S_OK,"record independent control readback");
    }
    submitDraw(state.actual,index);return index;
}
void compareJob(ReuseState& state,RetainedGrassOnceJob& job,std::size_t control)
{
    need(state.actual.fixture.drain(),"retire real Job and independent control");
    need(state.actual.renderers[control]->ready()==S_OK,"independent control fence completed");
    for(unsigned plane=0;plane<4;++plane)
    {
        const auto* image=job.readback(plane);bool same=false;need(image!=nullptr,"Job owns every MRT/depth readback");
        need(image->comparePixelBits(state.actual.images[control][plane],true,same)==S_OK,"compare complete 16x16 images");
        need(same,"cached Job and independent UPLOAD control match all MRT/depth pixel bits");
    }
    ++reuseEvidence.pixelPairs;
}
void exactDefaultBytes(ReuseState& state,RetainedGrassOnceJob& job,const GrassSnapshot& source)
{
    GeometryReadback owned;
    need(owned.binding.create(*job.request()->geometry(),*job.request()->source())==S_OK,"borrow exact cached packet for byte oracle");
    need(owned.binding.acquire()==S_OK,"acquire byte-oracle read before recording");
    const auto view=owned.binding.view();D3D12_HEAP_PROPERTIES vertexHeap{},indexHeap{};
    need(view.vertexBuffer->GetHeapProperties(&vertexHeap,nullptr)==S_OK && view.indexBuffer->GetHeapProperties(&indexHeap,nullptr)==S_OK &&
        vertexHeap.Type==D3D12_HEAP_TYPE_DEFAULT && indexHeap.Type==D3D12_HEAP_TYPE_DEFAULT,"cached VB and IB really reside in DEFAULT heaps");
    owned.vertexBytes=source.vertices().size()*sizeof(GrassVertex);owned.indexBytes=source.indices().size()*sizeof(std::uint32_t);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=owned.vertexBytes+owned.indexBytes;
    desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    need(state.actual.fixture.device()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,
        nullptr,IID_PPV_ARGS(&owned.bytes))==S_OK,"allocate exact geometry byte readback");
    need(state.actual.fixture.device()->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&owned.allocator))==S_OK,"byte oracle allocator");
    need(state.actual.fixture.device()->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,owned.allocator.Get(),nullptr,
        IID_PPV_ARGS(&owned.list))==S_OK,"byte oracle command list");
    // COMMON buffers promote to COPY_SOURCE and decay at this Execute boundary.
    owned.list->CopyBufferRegion(owned.bytes.Get(),0,view.vertexBuffer,0,owned.vertexBytes);
    owned.list->CopyBufferRegion(owned.bytes.Get(),owned.vertexBytes,view.indexBuffer,0,owned.indexBytes);
    need(owned.list->Close()==S_OK,"close exact geometry byte commands");
    state.bytes.push_back(std::move(owned));auto& active=state.bytes.back();
    state.actual.fixture.markExternalExecutionPossible();active.binding.executionPossible();
    ID3D12CommandList* lists[]={active.list.Get()};state.actual.fixture.direct()->ExecuteCommandLists(1,lists);
    need(active.binding.sealSubmitted()==S_OK,"seal byte oracle only after actual DIRECT Execute");
    need(state.actual.fixture.drain(),"retire byte oracle commands before CPU Map");
    void* memory=nullptr;D3D12_RANGE range{0,static_cast<SIZE_T>(desc.Width)};
    need(active.bytes->Map(0,&range,&memory)==S_OK,"map retired geometry byte oracle");
    const bool sameVertex=std::memcmp(memory,source.vertices().data(),static_cast<std::size_t>(active.vertexBytes))==0;
    const bool sameIndex=std::memcmp(static_cast<const std::uint8_t*>(memory)+active.vertexBytes,source.indices().data(),
        static_cast<std::size_t>(active.indexBytes))==0;
    D3D12_RANGE empty{0,0};active.bytes->Unmap(0,&empty);
    need(sameVertex && sameIndex,"all DEFAULT vertex and R32-index bytes match the accepted immutable packet");
    ++reuseEvidence.bytePairs;
    active.binding={};
}
Com<ID3D12Fence> blockCopy(ReuseState& state)
{
    Com<ID3D12Fence> gate;need(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))==S_OK,"separate test COPY gate");
    state.copyGates.push_back(gate);auto* copy=state.service.copyQueueForTesting();need(copy!=nullptr,"test-only borrowed real COPY queue");
    need(copy->Wait(gate.Get(),1)==S_OK,"delay COPY with a separate test fence, never the owner's completion fence");return gate;
}
void packetReuse(ReuseState& state,const SkyTextureSnapshot& texture)
{
    auto view=camera();const auto first=reuseMesh(texture,101);
    auto& initial=acceptJob(state,first,view,1);finishJob(state,initial);
    const auto firstControl=recordUploadControl(state,first,view);compareJob(state,initial,firstControl);exactDefaultBytes(state,initial,first);
    NativeGeometryCopyView original;need(initial.renderer()->geometryView(original)==S_OK,"first actual renderer geometry views");
    need(initial.request()->geometry()->logicalRevision()==1 && state.service.telemetry().cache.copy.copySubmissions==1,"first family version submits exactly one COPY");
    reuseEvidence.unchangedCopiesBefore=state.service.telemetry().cache.copy.copySubmissions;
    need(initial.closeNonBlocking()==S_OK,"release first Job bindings before persistent service");

    auto movedView=view;movedView.matrices[0].modelViewProjection[12]=.25f;
    const auto second=reuseMesh(texture,102);auto& reused=acceptJob(state,second,movedView,2);finishJob(state,reused);
    NativeGeometryCopyView same;need(reused.renderer()->geometryView(same)==S_OK,"reused actual renderer geometry views");
    need(same.vertexBuffer==original.vertexBuffer && same.indexBuffer==original.indexBuffer &&
        reused.request()->geometry()->logicalRevision()==1 && state.service.telemetry().cache.copy.copySubmissions==1,
        "new captured frame and matrices reuse exact unchanged VB/IB without another COPY");
    reuseEvidence.unchangedCopiesAfter=state.service.telemetry().cache.copy.copySubmissions;
    const auto movedControl=recordUploadControl(state,second,movedView);compareJob(state,reused,movedControl);
    bool sameImage=true;need(state.actual.images[firstControl][0].comparePixelBits(state.actual.images[movedControl][0],true,sameImage)==S_OK && !sameImage,
        "matrix-only request changes the image while immutable geometry is reused");
    exactDefaultBytes(state,reused,second);need(reused.closeNonBlocking()==S_OK,"release matrix-only Job");

    const auto changed=reuseMesh(texture,103,1);auto& updated=acceptJob(state,changed,view,3);
    need(updated.request()->geometry()->logicalRevision()==2,"same-count vertex mutation advances logical cache revision");
    NativeGeometryCopyView absent;need(updated.request()->geometry()->view(changed,absent)==E_PENDING,
        "exact N+1 is pending even though published old N exists");
    auto gate=blockCopy(state);state.actual.fixture.markExternalExecutionPossible();
    need(updated.poll(updated.key(),73,42)==NativeOnceResult::Pending && !updated.stats().gbufferSubmitted &&
        updated.request()->geometry()->view(changed,absent)==E_PENDING,"blocked exact N+1 never falls back to older published N");
    need(gate->Signal(1)==S_OK,"release independent vertex mutation COPY gate");finishJob(state,updated);
    const auto changedControl=recordUploadControl(state,changed,view);compareJob(state,updated,changedControl);exactDefaultBytes(state,updated,changed);
    need(state.service.telemetry().cache.copy.copySubmissions==2,"vertex-byte mutation produces exactly one additional COPY");
    reuseEvidence.vertexCopiesAfter=state.service.telemetry().cache.copy.copySubmissions;
    need(updated.closeNonBlocking()==S_OK,"release vertex-mutation Job");

    const auto indexed=reuseMesh(texture,104,2);auto& reindexed=acceptJob(state,indexed,view,4);finishJob(state,reindexed);
    need(reindexed.request()->geometry()->logicalRevision()==3 && state.service.telemetry().cache.copy.copySubmissions==3,
        "same-count R32-index byte mutation advances revision and uploads once");
    reuseEvidence.indexCopiesAfter=state.service.telemetry().cache.copy.copySubmissions;
    const auto indexControl=recordUploadControl(state,indexed,view);compareJob(state,reindexed,indexControl);exactDefaultBytes(state,reindexed,indexed);
    need(reindexed.closeNonBlocking()==S_OK,"release index-mutation Job");
    need(state.service.telemetry().reusedPackets==1 && state.service.telemetry().updatedPackets==3,"typed reuse/update counters match four actual Jobs");
}
void cancelledCopyRetry(ReuseState& state,const SkyTextureSnapshot& texture)
{
    const auto source=reuseMesh(texture,106,1);const auto view=camera();
    auto& cancelled=acceptJob(state,source,view,5);auto gate=blockCopy(state);
    state.actual.fixture.markExternalExecutionPossible();
    need(cancelled.poll(cancelled.key(),73,42)==NativeOnceResult::Pending && !cancelled.stats().gbufferSubmitted,
        "canceled request has a real blocked geometry upload and no raster submission");
    const auto copies=state.service.telemetry().cache.copy.copySubmissions;
    need(cancelled.request()->geometry()->logicalRevision()==4 && cancelled.closeNonBlocking()==S_OK,
        "cancel before geometry publication releases only the packet intent");
    const auto retained=state.service.telemetry();
    need(retained.activePackets==0 && retained.cache.copy.inFlightCopies==1 && retained.cache.cpuBytes>0,
        "cache retains the actual COPY owner and immutable CPU data after canceled packet close");
    reuseEvidence.cancelledCopyRetained=true;
    auto& retry=acceptJob(state,reuseMesh(texture,107,1),view,6);
    need(retry.request()->geometry()->logicalRevision()==4,"same bytes after cancel preserve exact pending logical revision");
    state.actual.fixture.markExternalExecutionPossible();
    need(retry.poll(retry.key(),73,42)==NativeOnceResult::Pending && !retry.stats().gbufferSubmitted &&
        state.service.telemetry().cache.copy.copySubmissions==copies,"retry adopts exact pending upload without another COPY or old-N rendering");
    need(gate->Signal(1)==S_OK,"release canceled/retried real COPY gate");finishJob(state,retry);
    const auto control=recordUploadControl(state,source,view);compareJob(state,retry,control);exactDefaultBytes(state,retry,source);
    need(state.service.telemetry().cache.copy.copySubmissions==copies && retry.closeNonBlocking()==S_OK,
        "retained pending version completes through the actual retry Job and closes safely");
    reuseEvidence.cancelledExactRetry=true;
}
GrassGeometryCopyPacket& packet(ReuseState& state,const GrassSnapshot& source,GrassGeometryFamily family)
{
    auto owned=std::make_unique<GrassGeometryCopyPacket>();auto& result=*owned;state.packets.push_back(std::move(owned));
    need(result.createCached(state.service,source,family)==S_OK,"accept explicit bounded packet family");return result;
}
void readyPacket(GrassGeometryCopyPacket& packet)
{
    const auto start=GetTickCount64();for(;;)
    {
        const auto hr=packet.poll();if(hr==S_OK)return;need(hr==E_PENDING,"packet bounded pending progress");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("packet publication timeout");Sleep(1);
    }
}
void boundedFamiliesAndClose(ReuseState& state,const SkyTextureSnapshot& texture)
{
    const auto source=reuseMesh(texture,105,2);auto& simple=packet(state,source,GrassGeometryFamily::Simple);
    GrassGeometryCopyPacket rejected;
    need(rejected.createCached(state.service,source,GrassGeometryFamily::Simple)==HRESULT_FROM_WIN32(ERROR_BUSY) &&
        state.service.telemetry().lastCheck==GrassGeometryCacheCheck::Busy,"same family has explicit typed Busy until packet close");
    auto& grass=packet(state,source,GrassGeometryFamily::Grass);readyPacket(simple);readyPacket(grass);
    need(state.service.telemetry().activePackets==2,"other bounded family can progress independently");
    auto owned=std::make_unique<NativeCopyGeometryBinding>();auto& binding=*owned;state.bindings.push_back(std::move(owned));
    need(binding.create(simple,source)==S_OK && state.service.telemetry().bindingBorrows==1,"idle binding is an explicit service borrow");
    need(simple.closeNonBlocking()==S_FALSE,"idle renderer-style binding prevents packet release");
    need(state.service.closeNonBlocking()==S_FALSE && state.service.telemetry().closing,"service close stops admission and retains live packets/bindings");
    need(binding.acquire()==E_ABORT,"closing service forbids new recording leases");
    binding={};need(simple.closeNonBlocking()==S_OK && grass.closeNonBlocking()==S_OK,"destroy bindings then release both family pins");
    need(state.service.telemetry().activePackets==0 && state.service.telemetry().bindingBorrows==0,"all family and idle holds accounted before real service close");
}
}
int main(int argc,char** argv)
{
    std::filesystem::path output;bool gbv=false;
    for(int n=1;n<argc;++n)
    { const std::string arg=argv[n];if(arg=="--output" && n+1<argc)output=std::filesystem::u8path(argv[++n]);else if(arg=="--gpu-validation")gbv=true;else return 2; }
    if(output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path()))return 2;
    int code=1;std::string status="FAIL",failure,adapter;unsigned warnings=0;bool complete=false;
    try
    {
        ReuseOwner owner;auto& state=owner.get();
        if(!state.actual.fixture.initialize(gbv,adapter)){status="NOT_RUN";code=77;failure="Required hardware/debug/validation unavailable";}
        else
        {
            NativeCopyTextureCacheConfig config;config.slotCount=1;config.uploadBytes=8192;config.destinationBytes=16*65536;
            config.cpuBytes=1024;config.maxEntries=4;config.maxVersions=8;
            need(state.actual.cache.create(state.actual.fixture.device(),state.actual.fixture.direct(),73,state.actual.inbox,config)==S_OK,"create real texture COPY cache");
            state.actual.cacheCreated=true;state.actual.inbox.configure(true,73);
            need(state.service.create(state.actual.fixture.device(),state.actual.fixture.direct(),73)==S_OK,"create persistent geometry cache with dedicated consumer fence");state.serviceCreated=true;
            Com<ID3D12CommandQueue> other;D3D12_COMMAND_QUEUE_DESC desc{};desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
            need(state.actual.fixture.device()->CreateCommandQueue(&desc,IID_PPV_ARGS(&other))==S_OK &&
                state.service.matchesConsumerQueue(state.actual.fixture.direct()) && !state.service.matchesConsumerQueue(other.Get()),"service binds actual canonical DIRECT queue identity");
            const auto token=ViewerTextureInbox::allocateResourceToken();publish(state.actual,token,147);const auto texture=waitPublished(state.actual,token);
            packetReuse(state,texture);cancelledCopyRetry(state,texture);boundedFamiliesAndClose(state,texture);
            complete=owner.close();need(complete,"all healthy Jobs/packets/service/texture owners close after actual test-tail retirement");
            collectReuseDebug(state.actual.fixture.info());warnings=checkDebug(state.actual.fixture.info());status="PASS";code=0;
        }
    }
    catch(const std::exception& error){failure=error.what();}
    const auto truth=code==0?"true":"false";
    const std::string report="{\"schema\":\"firedodo-f1-geometry-reuse-gpu-v1\",\"status\":"+quote(status)+",\"checks\":"+std::to_string(checks)+
        ",\"gpu_validation\":"+(gbv?"true":"false")+",\"adapter\":"+quote(adapter)+",\"failure\":"+quote(failure)+
        ",\"validation_warnings\":"+std::to_string(warnings)+",\"validation_diagnostics\":"+reuseDebug.json()+
        ",\"actual_cached_jobs\":"+std::to_string(reuseEvidence.acceptedJobs)+
        ",\"completed_cached_jobs\":"+std::to_string(reuseEvidence.completedJobs)+",\"all_mrt_depth_pairs\":"+std::to_string(reuseEvidence.pixelPairs)+
        ",\"default_byte_pairs\":"+std::to_string(reuseEvidence.bytePairs)+",\"unchanged_copies_before\":"+std::to_string(reuseEvidence.unchangedCopiesBefore)+
        ",\"unchanged_copies_after\":"+std::to_string(reuseEvidence.unchangedCopiesAfter)+",\"vertex_copies_after\":"+std::to_string(reuseEvidence.vertexCopiesAfter)+
        ",\"index_copies_after\":"+std::to_string(reuseEvidence.indexCopiesAfter)+",\"cancelled_copy_retained\":"+(reuseEvidence.cancelledCopyRetained?"true":"false")+
        ",\"cancelled_exact_retry\":"+(reuseEvidence.cancelledExactRetry?"true":"false")+","+
        "\"matrix_only_zero_extra_copy\":"+truth+",\"same_count_vertex_and_index_mutations\":"+truth+",\"exact_new_revision_pending\":"+truth+
        ",\"bounded_family_busy_and_idle_retention\":"+truth+",\"cleanup_complete\":"+(complete?"true":"false")+
        ",\"viewer_executed\":false,\"world_cache_qualified\":false,\"performance_qualified\":false}\n";
    try{writeNew(output,report);}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
    std::cout<<report;return code;
}
