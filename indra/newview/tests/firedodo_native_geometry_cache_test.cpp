// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Standalone reusable geometry cache: actual DEFAULT indexed geometry and
// immutable logical versions. No viewer, bridge, manual launcher or profile.
#define FIREDODO_GEOMETRY_COPY_TEST_HOOKS
#define FIREDODO_GEOMETRY_CACHE_TEST_HOOKS
#define main firedodo_geometry_cache_texture_reference_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main
#include "../firedodo_native_geometry_cache.h"
#include <d3dcompiler.h>
#include <array>
#include <cstddef>
#include <limits>

namespace
{
constexpr UINT geometryWidth=16, geometryHeight=16;
constexpr std::array<float,4> geometryClear{{.0625f,.125f,.25f,1.f}};
struct GeometryVertex { float position[3], color[4]; };
static_assert(sizeof(GeometryVertex)==28,"explicit fixture vertex layout");
struct GeometryFrame
{
    Com<ID3D12CommandAllocator> allocator;
    Com<ID3D12GraphicsCommandList> list;
    Com<ID3D12DescriptorHeap> rtvHeap;
    Com<ID3D12Resource> target,readback,uploadVertex,uploadIndex;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 readbackBytes=0;
};
struct GeometryState
{
    Fixture fixture;
    Com<ID3D12RootSignature> root;
    Com<ID3D12PipelineState> pipeline;
    std::vector<std::unique_ptr<GeometryFrame>> frames;
};

// Geometry draw/readback helpers copied verbatim from the frozen COPY fixture.
D3D12_RESOURCE_DESC geometryBufferDesc(UINT64 bytes)
{
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width=bytes;desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
    desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;return desc;
}

Com<ID3D12Resource> geometryBuffer(ID3D12Device* device,UINT64 bytes,
    D3D12_HEAP_TYPE type,D3D12_RESOURCE_STATES initial)
{
    D3D12_HEAP_PROPERTIES heap{};heap.Type=type;const auto desc=geometryBufferDesc(bytes);
    Com<ID3D12Resource> out;
    ok(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,initial,nullptr,
        IID_PPV_ARGS(&out)),"fixture geometry buffer allocation");return out;
}

void fillGeometryUpload(ID3D12Resource* buffer,const void* data,std::size_t bytes)
{
    void* memory=nullptr;const D3D12_RANGE empty{0,0};
    ok(buffer->Map(0,&empty,&memory),"map legacy UPLOAD control");
    std::memcpy(memory,data,bytes);const D3D12_RANGE written{0,bytes};buffer->Unmap(0,&written);
}

void createGeometryPipeline(GeometryState& state)
{
    const char shader[]=
        "struct V{float3 p:POSITION;float4 c:COLOR;};"
        "struct P{float4 p:SV_POSITION;float4 c:COLOR;};"
        "P vs(V v){P o;o.p=float4(v.p,1);o.c=v.c;return o;}"
        "float4 ps(P p):SV_TARGET{return p.c;}";
    Com<ID3DBlob> vertex,pixel,error,serialized;
    constexpr UINT flags=D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_WARNINGS_ARE_ERRORS|D3DCOMPILE_OPTIMIZATION_LEVEL3;
    auto hr=D3DCompile(shader,sizeof(shader)-1,"geometry-oracle",nullptr,nullptr,"vs","vs_5_0",
        flags,0,&vertex,&error);
    if(FAILED(hr))throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"geometry VS compile");
    error.Reset();hr=D3DCompile(shader,sizeof(shader)-1,"geometry-oracle",nullptr,nullptr,"ps","ps_5_0",
        flags,0,&pixel,&error);
    if(FAILED(hr))throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"geometry PS compile");
    D3D12_ROOT_SIGNATURE_DESC root{};root.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ok(D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error),"serialize empty geometry root");
    ok(state.fixture.device()->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
        IID_PPV_ARGS(&state.root)),"create geometry root signature");
    const std::array<D3D12_INPUT_ELEMENT_DESC,2> layout{{
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,12,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}}};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};pso.pRootSignature=state.root.Get();
    pso.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
    pso.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;pso.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable=TRUE;pso.DepthStencilState.DepthEnable=FALSE;
    pso.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;pso.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    pso.DepthStencilState.StencilEnable=FALSE;pso.SampleMask=UINT_MAX;
    pso.InputLayout={layout.data(),static_cast<UINT>(layout.size())};
    pso.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets=1;pso.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;pso.SampleDesc.Count=1;
    ok(state.fixture.device()->CreateGraphicsPipelineState(&pso,IID_PPV_ARGS(&state.pipeline)),"create indexed geometry PSO");
}

GeometryFrame& newGeometryFrame(GeometryState& state)
{
    auto owned=std::make_unique<GeometryFrame>();auto& frame=*owned;
    state.frames.push_back(std::move(owned));auto* device=state.fixture.device();
    ok(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&frame.allocator)),"geometry DIRECT allocator");
    ok(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,frame.allocator.Get(),nullptr,
        IID_PPV_ARGS(&frame.list)),"geometry DIRECT list");return frame;
}

void executeGeometryFrame(GeometryState& state,GeometryFrame& frame)
{
    ok(frame.list->Close(),"close geometry DIRECT list");
    state.fixture.markExternalExecutionPossible();ID3D12CommandList* lists[]{frame.list.Get()};
    state.fixture.direct()->ExecuteCommandLists(1,lists);
}

GeometryFrame& recordGeometryBytes(GeometryState& state,const NativeGeometryCopyView& view)
{
    auto& frame=newGeometryFrame(state);
    const auto vertexBytes=static_cast<UINT64>(view.vertexView.SizeInBytes);
    const auto indexBytes=static_cast<UINT64>(view.indexView.SizeInBytes);
    frame.readbackBytes=vertexBytes+indexBytes;
    frame.readback=geometryBuffer(state.fixture.device(),frame.readbackBytes,
        D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
    frame.list->CopyBufferRegion(frame.readback.Get(),0,view.vertexBuffer,0,vertexBytes);
    frame.list->CopyBufferRegion(frame.readback.Get(),vertexBytes,view.indexBuffer,0,indexBytes);
    executeGeometryFrame(state,frame);return frame;
}

void checkGeometryBytes(const GeometryFrame& frame,const GeometrySnapshot& expected)
{
    need(frame.readbackBytes==expected.totalBytes(),"VB plus IB readback uses exact logical payload size");
    void* data=nullptr;const D3D12_RANGE range{0,static_cast<SIZE_T>(frame.readbackBytes)};
    ok(frame.readback->Map(0,&range,&data),"map completed geometry byte oracle");
    const bool same=std::memcmp(data,expected.vertexData(),static_cast<std::size_t>(expected.vertexBytes()))==0 &&
        std::memcmp(static_cast<const std::uint8_t*>(data)+expected.vertexBytes(),expected.indexData(),
            static_cast<std::size_t>(expected.indexBytes()))==0;
    const D3D12_RANGE empty{0,0};frame.readback->Unmap(0,&empty);
    need(same,"DEFAULT vertex and R32 index buffers match immutable CPU bytes exactly");
}

GeometryFrame& recordGeometryDraw(GeometryState& state,const NativeGeometryCopyView* copy,
    const GeometrySnapshot& source)
{
    auto& frame=newGeometryFrame(state);auto* device=state.fixture.device();
    D3D12_VERTEX_BUFFER_VIEW vertex{};D3D12_INDEX_BUFFER_VIEW index{};
    if(copy){vertex=copy->vertexView;index=copy->indexView;}
    else
    {
        frame.uploadVertex=geometryBuffer(device,source.vertexBytes(),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
        frame.uploadIndex=geometryBuffer(device,source.indexBytes(),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
        D3D12_HEAP_PROPERTIES vertexHeap{},indexHeap{};
        ok(frame.uploadVertex->GetHeapProperties(&vertexHeap,nullptr),"inspect legacy control VB heap");
        ok(frame.uploadIndex->GetHeapProperties(&indexHeap,nullptr),"inspect legacy control IB heap");
        need(vertexHeap.Type==D3D12_HEAP_TYPE_UPLOAD && indexHeap.Type==D3D12_HEAP_TYPE_UPLOAD,
            "indexed-draw control really uses legacy UPLOAD VB and IB heaps");
        fillGeometryUpload(frame.uploadVertex.Get(),source.vertexData(),static_cast<std::size_t>(source.vertexBytes()));
        fillGeometryUpload(frame.uploadIndex.Get(),source.indexData(),static_cast<std::size_t>(source.indexBytes()));
        vertex={frame.uploadVertex->GetGPUVirtualAddress(),static_cast<UINT>(source.vertexBytes()),source.vertexStride()};
        index={frame.uploadIndex->GetGPUVirtualAddress(),static_cast<UINT>(source.indexBytes()),DXGI_FORMAT_R32_UINT};
    }
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC target{};target.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    target.Width=geometryWidth;target.Height=geometryHeight;target.DepthOrArraySize=target.MipLevels=1;
    target.Format=DXGI_FORMAT_R8G8B8A8_UNORM;target.SampleDesc.Count=1;target.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE clear{};clear.Format=target.Format;std::copy(geometryClear.begin(),geometryClear.end(),clear.Color);
    ok(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&target,D3D12_RESOURCE_STATE_RENDER_TARGET,
        &clear,IID_PPV_ARGS(&frame.target)),"offscreen geometry target");
    D3D12_DESCRIPTOR_HEAP_DESC descriptors{};descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;descriptors.NumDescriptors=1;
    ok(device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&frame.rtvHeap)),"geometry RTV heap");
    const auto rtv=frame.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    device->CreateRenderTargetView(frame.target.Get(),nullptr,rtv);
    frame.list->SetPipelineState(state.pipeline.Get());frame.list->SetGraphicsRootSignature(state.root.Get());
    frame.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    frame.list->IASetVertexBuffers(0,1,&vertex);frame.list->IASetIndexBuffer(&index);
    const D3D12_VIEWPORT viewport{0,0,static_cast<float>(geometryWidth),static_cast<float>(geometryHeight),0,1};
    const D3D12_RECT scissor{0,0,static_cast<LONG>(geometryWidth),static_cast<LONG>(geometryHeight)};
    frame.list->RSSetViewports(1,&viewport);frame.list->RSSetScissorRects(1,&scissor);
    frame.list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);frame.list->ClearRenderTargetView(rtv,geometryClear.data(),0,nullptr);
    frame.list->DrawIndexedInstanced(source.indexCount(),1,0,0,0);
    D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource=frame.target.Get();barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;
    barrier.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;frame.list->ResourceBarrier(1,&barrier);
    device->GetCopyableFootprints(&target,0,1,0,&frame.footprint,nullptr,nullptr,&frame.readbackBytes);
    frame.readback=geometryBuffer(device,frame.readbackBytes,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=frame.target.Get();
    from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;to.pResource=frame.readback.Get();
    to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=frame.footprint;
    frame.list->CopyTextureRegion(&to,0,0,0,&from,nullptr);executeGeometryFrame(state,frame);return frame;
}

std::vector<std::uint8_t> geometryImage(const GeometryFrame& frame)
{
    std::vector<std::uint8_t> out(geometryWidth*geometryHeight*4);void* data=nullptr;
    const D3D12_RANGE range{0,static_cast<SIZE_T>(frame.readbackBytes)};
    ok(frame.readback->Map(0,&range,&data),"map completed indexed draw image");
    for(UINT y=0;y<geometryHeight;++y)std::memcpy(out.data()+static_cast<std::size_t>(y)*geometryWidth*4,
        static_cast<const std::uint8_t*>(data)+frame.footprint.Offset+
            static_cast<std::size_t>(y)*frame.footprint.Footprint.RowPitch,geometryWidth*4);
    const D3D12_RANGE empty{0,0};frame.readback->Unmap(0,&empty);return out;
}

void checkGeometryDraw(const GeometryFrame& copy,const GeometryFrame& control)
{
    const auto actual=geometryImage(copy),legacy=geometryImage(control);
    need(actual==legacy,"all offscreen indexed-draw pixels match legacy UPLOAD control byte-for-byte");
    const std::array<std::uint8_t,4> clear{{16,32,64,255}};
    need(std::memcmp(actual.data(),clear.data(),clear.size())==0,"known corner retains the expected optimized clear color");
    std::size_t changed=0;
    for(std::size_t pixel=0;pixel<actual.size();pixel+=4)
        if(std::memcmp(actual.data()+pixel,actual.data(),4)!=0)++changed;
    need(changed>16 && changed<geometryWidth*geometryHeight-16,
        "indexed draw oracle contains visible triangle and untouched background");
}

struct CacheGeometryWarning
{
    unsigned id=0,category=0;std::uint64_t count=0;std::string sample;bool truncated=false;
};
struct CacheGeometryDiagnostics
{
    std::uint64_t stored=0,discarded=0,warnings=0,errors=0,corruptions=0,info=0,messages=0,overflow=0;
    std::vector<CacheGeometryWarning> histogram;
    std::string json() const
    {
        std::string out="{\"stored\":"+std::to_string(stored)+",\"discarded\":"+std::to_string(discarded)+
            ",\"warnings\":"+std::to_string(warnings)+",\"errors\":"+std::to_string(errors)+
            ",\"corruptions\":"+std::to_string(corruptions)+",\"info\":"+std::to_string(info)+
            ",\"messages\":"+std::to_string(messages)+",\"histogram_overflow\":"+std::to_string(overflow)+
            ",\"warning_histogram\":[";
        bool first=true;
        for(const auto& row:histogram)
        {
            if(!first)out+=',';first=false;
            out+="{\"id\":"+std::to_string(row.id)+",\"category\":"+std::to_string(row.category)+
                ",\"count\":"+std::to_string(row.count)+",\"sample_truncated\":"+(row.truncated?"true":"false")+
                ",\"raw_description_sample\":"+quote(row.sample)+"}";
        }
        return out+"]}";
    }
};
CacheGeometryDiagnostics cacheGeometryDiagnostics(ID3D12InfoQueue* queue)
{
    CacheGeometryDiagnostics out;out.stored=queue->GetNumStoredMessages();
    out.discarded=queue->GetNumMessagesDiscardedByMessageCountLimit();
    need(out.stored<=8192,"geometry-cache diagnostics have bounded message count");
    for(UINT64 index=0;index<out.stored;++index)
    {
        SIZE_T bytes=0;ok(queue->GetMessage(index,nullptr,&bytes),"query geometry-cache validation message");
        need(bytes>=sizeof(D3D12_MESSAGE)&&bytes<=65536,"bounded geometry-cache validation message allocation");
        std::vector<std::uint8_t> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        ok(queue->GetMessage(index,message,&bytes),"read raw geometry-cache validation message");
        switch(message->Severity)
        {
            case D3D12_MESSAGE_SEVERITY_ERROR:++out.errors;break;
            case D3D12_MESSAGE_SEVERITY_CORRUPTION:++out.corruptions;break;
            case D3D12_MESSAGE_SEVERITY_INFO:++out.info;break;
            case D3D12_MESSAGE_SEVERITY_MESSAGE:++out.messages;break;
            case D3D12_MESSAGE_SEVERITY_WARNING:++out.warnings;break;
            default:break;
        }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING)continue;
        const auto id=static_cast<unsigned>(message->ID);
        auto row=std::find_if(out.histogram.begin(),out.histogram.end(),[id](const CacheGeometryWarning& value){return value.id==id;});
        if(row!=out.histogram.end()){++row->count;continue;}
        if(out.histogram.size()==64){++out.overflow;continue;}
        CacheGeometryWarning warning;warning.id=id;warning.category=static_cast<unsigned>(message->Category);warning.count=1;
        const auto sample=(std::min)(static_cast<std::size_t>(message->DescriptionByteLength),std::size_t(2048));
        if(message->pDescription && sample)warning.sample.assign(message->pDescription,sample);
        if(!warning.sample.empty() && warning.sample.back()=='\0')warning.sample.pop_back();
        warning.truncated=static_cast<std::size_t>(message->DescriptionByteLength)>sample;
        out.histogram.push_back(std::move(warning));
    }
    return out;
}

struct MutableCacheGeometry
{
    std::uint64_t resource=0,revision=0;
    std::array<GeometryVertex,3> vertices{{
        {{-.75f,-.75f,.5f},{1.f,.125f,.25f,1.f}},
        {{0.f,.75f,.5f},{.25f,1.f,.125f,1.f}},
        {{.75f,-.75f,.5f},{.125f,.25f,1.f,1.f}}}};
    std::array<std::uint32_t,3> indices{{0u,1u,2u}};
    GeometrySnapshotSource source() const noexcept
    {
        return {resource,revision,reinterpret_cast<const std::uint8_t*>(vertices.data()),sizeof(vertices),
            static_cast<std::uint32_t>(sizeof(GeometryVertex)),indices.data(),indices.size()};
    }
    void mutateCaller() noexcept {std::memset(vertices.data(),0,sizeof(vertices));indices.fill(2u);}
};
MutableCacheGeometry cacheGeometry(std::uint64_t resource,std::uint64_t revision,unsigned variant=0)
{
    MutableCacheGeometry out;out.resource=resource;out.revision=revision;
    if(variant)for(auto& vertex:out.vertices)
    {
        vertex.position[0]*=variant==1?.5f:.75f;
        vertex.color[0]=variant==1?.0625f:.5f;
        vertex.color[2]=variant==1?.875f:.0625f;
    }
    if(variant==2)std::swap(out.indices[0],out.indices[2]);
    return out;
}
GeometrySnapshot cacheExpected(const MutableCacheGeometry& input)
{
    GeometrySnapshot out;
    need(GeometrySnapshot::capture(input.source(),out)==GeometrySnapshotCheck::Ready,"independent CPU control snapshot");
    return out;
}
struct CacheGeometryCase
{
    NativeGeometryCache cache;
    Com<ID3D12Fence> consumerFence,copyGate;
    Com<ID3D12CommandQueue> computeQueue;
    Com<ID3D12Fence> computeFence,computeGate,computeCleanupFence;
    TimelineKey directKey{};
    bool created=false;
};
struct CacheMultiConsumerEvidence
{
    bool completed=false;
    std::uint64_t directIdentity=0,computeIdentity=0,directValue=0,computeValue=0;
    std::size_t pendingVersions=0,pendingCpuBytes=0,finalVersions=0,finalCpuBytes=0;
    std::uint64_t finalCopySubmissions=0;
    std::string json() const
    {
        const std::string passed=completed?"true":"false";
        return "{\"completed\":"+passed+",\"actual_compute_queue\":"+passed+
            ",\"direct_identity\":"+std::to_string(directIdentity)+",\"compute_identity\":"+std::to_string(computeIdentity)+
            ",\"direct_value\":"+std::to_string(directValue)+",\"compute_value\":"+std::to_string(computeValue)+
            ",\"live_versions_while_compute_pending\":"+std::to_string(pendingVersions)+
            ",\"cpu_bytes_while_compute_pending\":"+std::to_string(pendingCpuBytes)+
            ",\"final_live_versions\":"+std::to_string(finalVersions)+",\"final_cpu_bytes\":"+std::to_string(finalCpuBytes)+
            ",\"final_copy_submissions\":"+std::to_string(finalCopySubmissions)+
            ",\"immutable_byte_oracles\":"+std::to_string(completed?2:0)+
            ",\"direct_complete_compute_pending_retains_n\":"+passed+",\"irrelevant_equal_fence_ignored\":"+passed+
            ",\"n_plus_2_backpressure_then_progress\":"+passed+",\"wrong_queue_kind_rejected_before_execute\":"+passed+
            ",\"wrong_epoch_rejected_before_execute\":"+passed+",\"close_succeeded\":"+passed+
            ",\"compute_shader_executed\":false,\"device_removal_injected\":false}";
    }
};
struct CacheGeometryState
{
    GeometryState actual;
    std::vector<std::unique_ptr<CacheGeometryCase>> cases;
    unsigned imageOracles=0,sequentialIdentities=0;
    bool poisonedOwnerRetained=false;
    CacheMultiConsumerEvidence multiConsumer;
};
class CacheGeometryOwner
{
    std::unique_ptr<CacheGeometryState> state=std::make_unique<CacheGeometryState>();
public:
    CacheGeometryState& get(){return *state;}
    bool close() noexcept
    {
        if(!state || !state->actual.fixture.device())return true;
        for(auto& item:state->cases)if(item->copyGate && FAILED(item->copyGate->Signal(1)))return false;
        for(auto& item:state->cases)if(item->computeGate && FAILED(item->computeGate->Signal(1)))return false;
        if(!state->actual.fixture.releaseGateNoThrow() || !state->actual.fixture.drain())return false;
        for(auto& item:state->cases)if(item->computeQueue && item->computeCleanupFence)
            if(FAILED(item->computeQueue->Signal(item->computeCleanupFence.Get(),1)) ||
                !waitFence(item->computeCleanupFence.Get(),1))return false;
        const auto start=GetTickCount64();
        for(auto& item:state->cases)while(item->created)
        {
            const auto hr=item->cache.closeNonBlocking();
            if(hr==S_OK){item->created=false;break;}
            if(FAILED(hr) || GetTickCount64()-start>=5000)return false;
            Sleep(1);
        }
        return true;
    }
    void quarantine() noexcept{(void)state.release();}
    ~CacheGeometryOwner(){if(!close())quarantine();}
};
NativeGeometryCacheConfig cacheGeometryConfig(std::uint64_t epoch,std::size_t entries=2)
{
    NativeGeometryCacheConfig out;out.copy.deviceEpoch=epoch;out.copy.slotCount=1;
    out.copy.uploadBytes=4096;out.copy.destinationBytes=8*65536;out.copy.maxVersions=4;
    out.maxEntries=entries;out.maxPendingJobs=(std::min)(std::size_t(2),entries);out.cpuBytes=4096;return out;
}
CacheGeometryCase& createCacheGeometryCase(CacheGeometryState& state,const NativeGeometryCacheConfig& config)
{
    auto owned=std::make_unique<CacheGeometryCase>();auto& item=*owned;state.cases.push_back(std::move(owned));
    need(item.cache.create(state.actual.fixture.device(),config)==S_OK,"create standalone immutable geometry cache");
    item.created=true;
    need(item.cache.telemetry().active && item.cache.telemetry().copy.actualCopyQueueType,"cache owns actual bounded COPY queue");
    ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&item.consumerFence)),"fresh cache consumer fence");
    need(item.cache.registerConsumerTimeline(QueueKind::Direct,state.actual.fixture.direct(),item.consumerFence.Get(),item.directKey)==S_OK,
        "cache binds exact DIRECT queue to fresh exclusive consumer fence");
    need(item.directKey.valid() && item.directKey.kind==QueueKind::Direct && item.directKey.deviceEpoch==config.copy.deviceEpoch &&
        item.directKey.identity>2,"cache consumer timeline cannot alias fixed texture IDs");
    return item;
}
void cacheProgress(GeometryCacheCheck value)
{
    const bool expected=value==GeometryCacheCheck::Ready || value==GeometryCacheCheck::Accepted || value==GeometryCacheCheck::PendingCopy ||
        value==GeometryCacheCheck::UploadFull || value==GeometryCacheCheck::ResidentBudget || value==GeometryCacheCheck::VersionsFull;
    need(expected,(std::string("healthy cache pump status: ")+geometryCacheCheckName(value)).c_str());
}
NativeGeometryCacheView waitCacheGeometry(CacheGeometryCase& item,GeometryCacheHandle handle,std::uint64_t revision)
{
    const auto start=GetTickCount64();
    for(;;)
    {
        cacheProgress(item.cache.pump(1));NativeGeometryCacheView out;
        const auto result=item.cache.latest(handle,out);
        if(result==GeometryCacheCheck::Ready && out.logicalRevision==revision)return out;
        need(result==GeometryCacheCheck::Ready || result==GeometryCacheCheck::PendingCopy,"publication waits on actual COPY completion");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("test-only geometry cache completion deadline");
        Sleep(1);
    }
}
void closeCacheGeometry(CacheGeometryCase& item)
{
    const auto start=GetTickCount64();
    for(;;)
    {
        const auto hr=item.cache.closeNonBlocking();
        if(hr==S_OK){item.created=false;return;}
        need(hr==S_FALSE,"deferred cache close preserves unresolved GPU requirements");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("test-only geometry cache close deadline");
        Sleep(1);
    }
}
GeometryCacheHandle registerCacheGeometry(CacheGeometryCase& item,std::uint64_t resource)
{
    GeometryCacheHandle out;
    need(item.cache.registerResource(resource,out)==GeometryCacheCheck::Ready && out.valid(),"register stable logical geometry identity");
    GeometryCacheHandle repeated;
    need(item.cache.registerResource(resource,repeated)==GeometryCacheCheck::Unchanged && repeated==out,"repeat registration preserves slot generation");
    return out;
}
void checkCacheGeometryView(const NativeGeometryCacheView& view,const GeometrySnapshot& expected,
    GeometryCacheHandle handle,std::uint64_t resource,std::uint64_t revision)
{
    need(view.handle==handle && view.logicalResource==resource && view.logicalRevision==revision,"logical publication metadata is independent of physical ticket");
    const auto& geometry=view.geometry;
    need(geometry.vertexBuffer && geometry.indexBuffer,"published cache view includes both GPU buffers");
    need(geometry.ticket.deviceEpoch==handle.deviceEpoch && geometry.ticket.resource==static_cast<std::uint64_t>(handle.slot)+1 &&
        geometry.ticket.revision>0,"physical namespace is bounded slot+1 with positive monotonic revision");
    D3D12_HEAP_PROPERTIES vertex{},index{};
    ok(geometry.vertexBuffer->GetHeapProperties(&vertex,nullptr),"query actual cache VB heap");
    ok(geometry.indexBuffer->GetHeapProperties(&index,nullptr),"query actual cache IB heap");
    need(vertex.Type==D3D12_HEAP_TYPE_DEFAULT && index.Type==D3D12_HEAP_TYPE_DEFAULT,"cache really publishes DEFAULT VB and IB");
    need(geometry.vertexBuffer->GetDesc().Dimension==D3D12_RESOURCE_DIMENSION_BUFFER &&
        geometry.indexBuffer->GetDesc().Dimension==D3D12_RESOURCE_DIMENSION_BUFFER,"cache resources really are buffers");
    need(geometry.vertexView.BufferLocation==geometry.vertexBuffer->GetGPUVirtualAddress() && geometry.vertexView.SizeInBytes==expected.vertexBytes() &&
        geometry.vertexView.StrideInBytes==expected.vertexStride(),"cache VBV exact address, length and stride");
    need(geometry.indexView.BufferLocation==geometry.indexBuffer->GetGPUVirtualAddress() && geometry.indexView.SizeInBytes==expected.indexBytes() &&
        geometry.indexView.Format==DXGI_FORMAT_R32_UINT,"cache IBV exact address, R32 format and length");
    need(geometry.vertexCount==expected.vertexCount() && geometry.indexCount==expected.indexCount(),"cache preserves immutable vertex and index counts");
}
CompletionPoint sealCacheGeometry(CacheGeometryCase& item,const NativeGeometryCacheLease& lease)
{
    CompletionPoint out;need(item.cache.seal(lease,out)==S_OK && out.valid(),"seal cache lease only after actual DIRECT Execute");return out;
}
void checkCacheGeometryBytes(CacheGeometryState& state,CacheGeometryCase& item,const NativeGeometryCacheView& source,const GeometrySnapshot& expected)
{
    NativeGeometryCacheLease held;NativeGeometryCopyView geometry;
    need(item.cache.acquire(source,item.directKey,held,geometry)==S_OK,"acquire exact cache version before byte readback");
    auto& frame=recordGeometryBytes(state.actual,geometry);const auto point=sealCacheGeometry(item,held);
    need(state.actual.fixture.drain() && waitFence(item.consumerFence.Get(),point.value),"retire exact DIRECT byte-oracle requirement");
    checkGeometryBytes(frame,expected);cacheProgress(item.cache.pump(1));
}
void cacheUnchangedAndLogicalValidation(CacheGeometryState& state)
{
    auto& item=createCacheGeometryCase(state,cacheGeometryConfig(801));const auto handle=registerCacheGeometry(item,1001);
    auto source=cacheGeometry(1001,1);const auto expected=cacheExpected(source);
    need(item.cache.update(handle,source.source())==GeometryCacheCheck::Accepted,"accept first immutable geometry update");
    source.mutateCaller();const auto first=waitCacheGeometry(item,handle,1);checkCacheGeometryView(first,expected,handle,1001,1);
    checkCacheGeometryBytes(state,item,first,expected);
    auto identical=cacheGeometry(1001,1);const auto before=item.cache.telemetry();
    for(unsigned n=0;n<4;++n)need(item.cache.update(handle,identical.source())==GeometryCacheCheck::Unchanged,"same logical revision and exact payload/layout is unchanged");
    cacheProgress(item.cache.pump(1));NativeGeometryCacheView unchanged;
    need(item.cache.latest(handle,unchanged)==GeometryCacheCheck::Ready && unchanged.geometry.ticket.serial==first.geometry.ticket.serial &&
        item.cache.telemetry().copy.copySubmissions==before.copy.copySubmissions && item.cache.telemetry().unchangedUpdates==before.unchangedUpdates+4,
        "unchanged geometry preserves exact physical version with zero extra COPY submissions");
    auto conflict=cacheGeometry(1001,1,1);
    need(item.cache.update(handle,conflict.source())==GeometryCacheCheck::RevisionConflict,"same revision with different vertex bytes cannot alias unchanged");
    conflict=cacheGeometry(1001,1);std::swap(conflict.indices[0],conflict.indices[1]);
    need(item.cache.update(handle,conflict.source())==GeometryCacheCheck::RevisionConflict,"same revision with different R32 indices is rejected");
    auto wrongLayout=identical.source();wrongLayout.vertexStride=4;
    need(item.cache.update(handle,wrongLayout)==GeometryCacheCheck::RevisionConflict,"same revision with different valid vertex layout is rejected");
    auto wrongResource=identical.source();++wrongResource.resource;
    need(item.cache.update(handle,wrongResource)==GeometryCacheCheck::Invalid,"logical source ID must match registered resource");
    auto stale=handle;++stale.deviceEpoch;NativeGeometryCacheView empty;
    need(item.cache.latest(stale,empty)==GeometryCacheCheck::Stale && !empty.geometry.vertexBuffer,"wrong device epoch cannot expose physical buffers");
    auto foreign=handle;++foreign.owner;
    need(item.cache.update(foreign,identical.source())==GeometryCacheCheck::Stale,"foreign owner cannot update matching slot and revision");
    NativeGeometryCacheLease lease;NativeGeometryCopyView raw;auto badTimeline=item.directKey;++badTimeline.identity;
    need(FAILED(item.cache.acquire(first,badTimeline,lease,raw)) && !lease.geometry.valid(),"unregistered fence identity cannot acquire cached geometry");
    need(item.cache.acquire(first,item.directKey,lease,raw)==S_OK,"reserve cache version for cancellation before Execute");
    auto forged=lease;++forged.geometry.timeline.identity;CompletionPoint noSignal;
    need(FAILED(item.cache.seal(forged,noSignal)) && !noSignal.valid() && FAILED(item.cache.cancel(forged)),"forged lease cannot signal or cancel genuine reservation");
    need(item.cache.cancel(lease)==S_OK && FAILED(item.cache.cancel(lease)),"unsubmitted lease cancellation is exact and one-shot");
    auto higher=cacheGeometry(1001,2);const auto higherExpected=cacheExpected(higher);
    need(item.cache.update(handle,higher.source())==GeometryCacheCheck::Accepted,"higher logical revision deliberately remains a new version even with equal bytes");
    const auto second=waitCacheGeometry(item,handle,2);
    need(second.geometry.ticket.serial!=first.geometry.ticket.serial && item.cache.telemetry().copy.copySubmissions==before.copy.copySubmissions+1,
        "higher revision is not semantically collapsed into unchanged");
    checkCacheGeometryBytes(state,item,second,higherExpected);closeCacheGeometry(item);
}
void cacheVersionsAndDirectRetention(CacheGeometryState& state)
{
    auto config=cacheGeometryConfig(802,1);config.copy.maxVersions=2;
    auto& item=createCacheGeometryCase(state,config);const auto handle=registerCacheGeometry(item,2001);
    auto source=cacheGeometry(2001,1);const auto old=cacheExpected(source);
    need(item.cache.update(handle,source.source())==GeometryCacheCheck::Accepted,"stage cache N");source.mutateCaller();
    const auto first=waitCacheGeometry(item,handle,1);const auto before=item.cache.telemetry();
    state.actual.fixture.blockConsumer(1);NativeGeometryCacheLease held;NativeGeometryCopyView oldRaw;
    need(item.cache.acquire(first,item.directKey,held,oldRaw)==S_OK,"acquire N before any delayed DIRECT recording");
    auto& oldDraw=recordGeometryDraw(state.actual,&oldRaw,old);const auto oldDone=sealCacheGeometry(item,held);
    auto& oldControl=recordGeometryDraw(state.actual,nullptr,old);
    auto input=cacheGeometry(2001,2,1);const auto newer=cacheExpected(input);
    need(item.cache.update(handle,input.source())==GeometryCacheCheck::Accepted,"cache stages N+1 independently of held DIRECT N");
    NativeGeometryCacheView pending;
    need(item.cache.latest(handle,pending)==GeometryCacheCheck::Ready && pending.logicalRevision==1 &&
        item.cache.exact(handle,2,pending)==GeometryCacheCheck::PendingCopy,"N remains published while exact N+1 is pending");
    input.mutateCaller();const auto next=waitCacheGeometry(item,handle,2);const auto coexist=item.cache.telemetry();
    need(item.consumerFence->GetCompletedValue()<oldDone.value && coexist.copy.uploadBytesInUse==0 &&
        coexist.copy.liveVersions==before.copy.liveVersions+1 && coexist.cpuBytes==before.cpuBytes+newer.totalBytes(),
        "COPY staging retires independently while both old/new DEFAULT pairs and owned CPU versions remain");
    const auto va=geometryBufferDesc(old.vertexBytes()),ib=geometryBufferDesc(old.indexBytes());
    const auto allocated=state.actual.fixture.device()->GetResourceAllocationInfo(0,1,&va).SizeInBytes+
        state.actual.fixture.device()->GetResourceAllocationInfo(0,1,&ib).SizeInBytes;
    need(coexist.copy.residentDestinationBytes==before.copy.residentDestinationBytes+allocated,"old destination retention accounts for both exact physical allocation sizes");
    NativeGeometryCacheLease denied;NativeGeometryCopyView empty;
    need(item.cache.exact(handle,1,pending)==GeometryCacheCheck::Stale && FAILED(item.cache.acquire(first,item.directKey,denied,empty)),
        "published N+1 prevents new acquisitions of retiring N without breaking existing requirements");
    need(item.cache.acquire(next,item.directKey,held,empty)==S_OK,"acquire N+1 before its delayed byte oracle");
    auto& bytes=recordGeometryBytes(state.actual,empty);const auto bytesDone=sealCacheGeometry(item,held);
    need(item.cache.acquire(next,item.directKey,held,empty)==S_OK,"acquire N+1 before real indexed draw");
    auto& nextDraw=recordGeometryDraw(state.actual,&empty,newer);const auto drawDone=sealCacheGeometry(item,held);
    auto& nextControl=recordGeometryDraw(state.actual,nullptr,newer);
    auto third=cacheGeometry(2001,3,2);const auto thirdExpected=cacheExpected(third);
    need(item.cache.update(handle,third.source())==GeometryCacheCheck::Accepted && item.cache.pump(1)==GeometryCacheCheck::VersionsFull,
        "live N and N+1 exhaust version slots without discarding queued latest update");
    need(item.cache.latest(handle,pending)==GeometryCacheCheck::Ready && pending.logicalRevision==2,"version pressure preserves latest ready N+1");
    state.actual.fixture.releaseConsumer();need(state.actual.fixture.drain() && waitFence(item.consumerFence.Get(),drawDone.value) &&
        item.consumerFence->GetCompletedValue()>=bytesDone.value,"retire actual N and N+1 DIRECT consumers");
    checkGeometryBytes(bytes,newer);checkGeometryDraw(oldDraw,oldControl);checkGeometryDraw(nextDraw,nextControl);state.imageOracles+=2;
    need(geometryImage(oldDraw)!=geometryImage(nextDraw),"old/new visible draw outputs differ non-vacuously");
    const auto latest=waitCacheGeometry(item,handle,3);checkCacheGeometryBytes(state,item,latest,thirdExpected);closeCacheGeometry(item);
}
void cacheLatestWins(CacheGeometryState& state)
{
    auto& item=createCacheGeometryCase(state,cacheGeometryConfig(803,1));const auto handle=registerCacheGeometry(item,3001);
    auto first=cacheGeometry(3001,1);const auto original=cacheExpected(first);
    need(item.cache.update(handle,first.source())==GeometryCacheCheck::Accepted,"publish first latest-wins base");
    const auto published=waitCacheGeometry(item,handle,1);(void)published;
    const auto before=item.cache.telemetry();auto superseded=cacheGeometry(3001,2,1),latest=cacheGeometry(3001,3,2);
    const auto expected=cacheExpected(latest);
    need(item.cache.update(handle,superseded.source())==GeometryCacheCheck::Accepted &&
        item.cache.update(handle,latest.source())==GeometryCacheCheck::Accepted,"coalesce two immutable unsent revisions");
    superseded.mutateCaller();latest.mutateCaller();const auto queued=item.cache.telemetry();
    need(queued.pendingJobs==1 && queued.coalescedUpdates==before.coalescedUpdates+1 && queued.copy.copySubmissions==before.copy.copySubmissions,
        "superseded CPU revision does not consume a second job or submit any COPY");
    NativeGeometryCacheView out;
    need(item.cache.exact(handle,2,out)==GeometryCacheCheck::Stale && item.cache.latest(handle,out)==GeometryCacheCheck::Ready && out.logicalRevision==1,
        "unsent N+1 is explicitly stale while published N survives");
    const auto next=waitCacheGeometry(item,handle,3);
    need(item.cache.telemetry().copy.copySubmissions==before.copy.copySubmissions+1,"only N+2 reaches the actual COPY queue");
    checkCacheGeometryBytes(state,item,next,expected);
    NativeGeometryCacheLease held;NativeGeometryCopyView geometry;need(item.cache.acquire(next,item.directKey,held,geometry)==S_OK,"acquire latest-wins draw");
    auto& draw=recordGeometryDraw(state.actual,&geometry,expected);const auto done=sealCacheGeometry(item,held);
    auto& control=recordGeometryDraw(state.actual,nullptr,expected);auto& oldControl=recordGeometryDraw(state.actual,nullptr,original);
    need(state.actual.fixture.drain() && waitFence(item.consumerFence.Get(),done.value),"complete latest-wins real indexed draw");
    checkGeometryDraw(draw,control);++state.imageOracles;
    need(geometryImage(draw)!=geometryImage(oldControl),"latest-wins output cannot silently show stale original geometry");closeCacheGeometry(item);
}
void cacheSequentialIdentities(CacheGeometryState& state)
{
    auto& item=createCacheGeometryCase(state,cacheGeometryConfig(804,1));std::uint64_t previousRevision=0,previousGeneration=0;
    GeometryCacheHandle previous{};NativeGeometryCacheView previousView{};
    for(unsigned n=0;n<96;++n)
    {
        const auto resource=std::uint64_t(10000)+n;const auto handle=registerCacheGeometry(item,resource);
        need(handle.slot==0 && handle.generation>previousGeneration,"logical generation advances in one fixed reusable slot");
        if(previous.valid())
        {
            NativeGeometryCacheView stale;
            need(item.cache.latest(previous,stale)==GeometryCacheCheck::Stale && item.cache.remove(previous)==GeometryCacheCheck::Stale,
                "old generation cannot lookup or remove current slot occupant");
            NativeGeometryCacheLease rejected;NativeGeometryCopyView empty;
            need(FAILED(item.cache.acquire(previousView,item.directKey,rejected,empty)) && !rejected.geometry.valid() && !empty.vertexBuffer,
                "stale generation cannot acquire physical bytes belonging to reused slot");
        }
        auto input=cacheGeometry(resource,1,n%3);const auto expected=cacheExpected(input);
        need(item.cache.update(handle,input.source())==GeometryCacheCheck::Accepted,"new sequential logical identity is admitted beyond 32 old ledger IDs");
        input.mutateCaller();const auto view=waitCacheGeometry(item,handle,1);
        checkCacheGeometryView(view,expected,handle,resource,1);
        need(view.geometry.ticket.resource==1 && view.geometry.ticket.revision>previousRevision,"physical slot ID remains1 and revision never resets across generations");
        checkCacheGeometryBytes(state,item,view,expected);previousRevision=view.geometry.ticket.revision;previousGeneration=handle.generation;previous=handle;previousView=view;
        need(item.cache.remove(handle)==GeometryCacheCheck::Removed,"logical removal drains completed version");cacheProgress(item.cache.pump(1));
        const auto empty=item.cache.telemetry();need(empty.entries==0 && empty.retiringEntries==0 && empty.cpuBytes==0 &&
            empty.copy.residentDestinationBytes==0 && empty.copy.liveVersions==0,"completed identity releases CPU reservation and both physical buffers before reuse");
        ++state.sequentialIdentities;
    }
    need(state.sequentialIdentities==96 && item.cache.telemetry().copy.copySubmissions==96,"all96 distinct logical IDs use one non-exhausted physical queue ledger");
    closeCacheGeometry(item);
}

void cacheCpuAndJobBudgets(CacheGeometryState& state)
{
    auto jobsConfig=cacheGeometryConfig(805);jobsConfig.maxPendingJobs=1;
    auto& jobs=createCacheGeometryCase(state,jobsConfig);const auto a=registerCacheGeometry(jobs,4001),b=registerCacheGeometry(jobs,4002);
    auto av=cacheGeometry(4001,1),bv=cacheGeometry(4002,1);
    need(jobs.cache.update(a,av.source())==GeometryCacheCheck::Accepted && jobs.cache.update(b,bv.source())==GeometryCacheCheck::JobsFull,
        "pending job cap is independent of valid free logical entries and CPU bytes");
    need(jobs.cache.telemetry().pendingJobs==1 && jobs.cache.telemetry().copy.copySubmissions==0,"job rejection neither uploads nor replaces admitted work");
    need(jobs.cache.remove(a)==GeometryCacheCheck::Removed && jobs.cache.telemetry().cpuBytes==0,"remove-before-pump cancels only unsent CPU reservation");
    need(jobs.cache.update(b,bv.source())==GeometryCacheCheck::Accepted,"freed CPU job permits another stable identity");closeCacheGeometry(jobs);
    auto cpuConfig=cacheGeometryConfig(806);const auto payload=av.source().vertexBytes+av.source().indexCount*4;cpuConfig.cpuBytes=payload*2;
    auto& cpu=createCacheGeometryCase(state,cpuConfig);const auto ca=registerCacheGeometry(cpu,4101),cb=registerCacheGeometry(cpu,4102);
    auto first=cacheGeometry(4101,1),other=cacheGeometry(4102,1),replacement=cacheGeometry(4101,2,1);const auto expected=cacheExpected(replacement);
    need(cpu.cache.update(ca,first.source())==GeometryCacheCheck::Accepted && cpu.cache.update(cb,other.source())==GeometryCacheCheck::Accepted,
        "two exact CPU payload reservations fit independent CPU byte cap");
    const auto before=cpu.cache.telemetry();
    need(cpu.cache.update(ca,replacement.source())==GeometryCacheCheck::CpuBudget && cpu.cache.telemetry().cpuBytes==before.cpuBytes &&
        cpu.cache.telemetry().pendingJobs==2,"replacement must budget old plus candidate capture peak before atomically swapping");
    need(cpu.cache.remove(cb)==GeometryCacheCheck::Removed && cpu.cache.update(ca,replacement.source())==GeometryCacheCheck::Accepted,
        "released unrelated CPU reservation permits transactional replacement");
    need(cpu.cache.telemetry().cpuBytes==payload && cpu.cache.telemetry().cpuPeakBytes==payload*2,"replacement frees superseded payload and records true temporary peak");
    const auto latest=waitCacheGeometry(cpu,ca,2);checkCacheGeometryBytes(state,cpu,latest,expected);closeCacheGeometry(cpu);
    auto largeConfig=cacheGeometryConfig(807,1);largeConfig.cpuBytes=1024*1024;
    auto& large=createCacheGeometryCase(state,largeConfig);const auto handle=registerCacheGeometry(large,4201);
    std::vector<GeometryVertex> vertices(200);std::array<std::uint32_t,3> indices{{0u,1u,2u}};
    GeometrySnapshotSource huge{4201,1,reinterpret_cast<const std::uint8_t*>(vertices.data()),vertices.size()*sizeof(GeometryVertex),
        static_cast<std::uint32_t>(sizeof(GeometryVertex)),indices.data(),indices.size()};
    need(large.cache.update(handle,huge)==GeometryCacheCheck::Oversize && large.cache.telemetry().cpuBytes==0 &&
        large.cache.telemetry().copy.residentDestinationBytes==0,"oversized upload-slot source rejected before reservation or DEFAULT allocation");
    auto invalid=cacheGeometry(4201,1);invalid.indices[1]=3u;
    need(large.cache.update(handle,invalid.source())==GeometryCacheCheck::Invalid && large.cache.telemetry().cpuBytes==0,
        "invalid R32 index is rejected without stranded CPU accounting");closeCacheGeometry(large);
}
void cacheDestinationAndStagingBudgets(CacheGeometryState& state)
{
    auto source=cacheGeometry(5001,1);const auto expected=cacheExpected(source);const auto vertex=geometryBufferDesc(expected.vertexBytes()),index=geometryBufferDesc(expected.indexBytes());
    const auto allocated=state.actual.fixture.device()->GetResourceAllocationInfo(0,1,&vertex).SizeInBytes+
        state.actual.fixture.device()->GetResourceAllocationInfo(0,1,&index).SizeInBytes;
    auto residentConfig=cacheGeometryConfig(808,1);residentConfig.copy.destinationBytes=allocated;
    auto& resident=createCacheGeometryCase(state,residentConfig);auto handle=registerCacheGeometry(resident,5001);
    need(resident.cache.update(handle,source.source())==GeometryCacheCheck::Accepted,"first version fits exact physical DEFAULT allocation cap");
    (void)waitCacheGeometry(resident,handle,1);auto newer=cacheGeometry(5001,2,1);const auto newExpected=cacheExpected(newer);
    need(resident.cache.update(handle,newer.source())==GeometryCacheCheck::Accepted && resident.cache.pump(1)==GeometryCacheCheck::ResidentBudget,
        "resident bytes block next version despite free staging and version slots");
    NativeGeometryCacheView old;
    need(resident.cache.latest(handle,old)==GeometryCacheCheck::Ready && old.logicalRevision==1 && resident.cache.telemetry().copy.uploadBytesInUse==0 &&
        resident.cache.telemetry().copy.residentDestinationBytes==allocated,"resident pressure keeps old ready publication and distinct full physical-byte accounting");
    need(resident.cache.remove(handle)==GeometryCacheCheck::Removed,"remove drops blocked latest CPU update and old completed GPU version");
    handle=registerCacheGeometry(resident,5001);need(resident.cache.update(handle,newer.source())==GeometryCacheCheck::Accepted,"actual DEFAULT retirement restores byte budget");
    const auto latest=waitCacheGeometry(resident,handle,2);checkCacheGeometryBytes(state,resident,latest,newExpected);closeCacheGeometry(resident);
    auto& staging=createCacheGeometryCase(state,cacheGeometryConfig(809));const auto a=registerCacheGeometry(staging,5101),b=registerCacheGeometry(staging,5102);
    auto av=cacheGeometry(5101,1),bv=cacheGeometry(5102,1,1);const auto be=cacheExpected(bv);
    ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&staging.copyGate)),"separate cache COPY oracle gate");
    auto* copy=staging.cache.copyQueueForTesting();need(copy && copy->GetDesc().Type==D3D12_COMMAND_LIST_TYPE_COPY,"borrow actual cache COPY queue under test macro");
    ok(copy->Wait(staging.copyGate.Get(),1),"hold actual staging submission behind independent gate");
    need(staging.cache.update(a,av.source())==GeometryCacheCheck::Accepted && staging.cache.pump(1)==GeometryCacheCheck::Accepted,"stage and submit first cache copy");
    need(staging.cache.update(b,bv.source())==GeometryCacheCheck::Accepted && staging.cache.pump(1)==GeometryCacheCheck::UploadFull,
        "held COPY slot backpressures another CPU-admitted identity without pretending resident budget is full");
    NativeGeometryCacheView pending;need(staging.cache.latest(a,pending)==GeometryCacheCheck::PendingCopy &&
        staging.cache.latest(b,pending)==GeometryCacheCheck::PendingCopy && staging.cache.telemetry().pendingJobs==1,
        "both held and not-yet-uploaded versions remain unpublished");
    ok(staging.copyGate->Signal(1),"release only independent COPY gate");(void)waitCacheGeometry(staging,a,1);
    const auto view=waitCacheGeometry(staging,b,1);checkCacheGeometryBytes(state,staging,view,be);closeCacheGeometry(staging);
}
void cachePartialAdmissionRetry(CacheGeometryState& state)
{
    auto config=cacheGeometryConfig(810);config.copy.slotCount=2;config.copy.uploadBytes=8192;
    auto& item=createCacheGeometryCase(state,config);const auto a=registerCacheGeometry(item,6001),b=registerCacheGeometry(item,6002);
    auto first=cacheGeometry(6001,1),second=cacheGeometry(6002,1,1);const auto ae=cacheExpected(first),be=cacheExpected(second);
    ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&item.copyGate)),"separate admission-retry COPY gate");
    ok(item.cache.copyQueueForTesting()->Wait(item.copyGate.Get(),1),"block physical recovery COPY independently");
    need(item.cache.update(a,first.source())==GeometryCacheCheck::Accepted && item.cache.update(b,second.source())==GeometryCacheCheck::Accepted,
        "two CPU snapshots are independently reserved before batched admission");
    item.cache.failAdmissionForTesting(1,E_OUTOFMEMORY);
    need(item.cache.pump(2)==GeometryCacheCheck::AllocationFailure && item.cache.lastError()==E_OUTOFMEMORY,"inject deterministic second-admission failure before its GPU enqueue");
    const auto failed=item.cache.telemetry();need(!failed.poisoned && failed.copy.queuedJobs==1 && failed.copy.copySubmissions==0 && failed.pendingJobs==1,
        "partial allocation failure retains first unsent GPU job and second CPU snapshot without false submission");
    need(item.cache.pump(1)==GeometryCacheCheck::Accepted,"next bounded pump recovers previously enqueued GPU job");
    const auto recovered=item.cache.telemetry();need(recovered.copy.copySubmissions==1 && recovered.copy.inFlightCopies==1 && recovered.copy.queuedJobs==0 && recovered.pendingJobs==1,
        "one-job retry budget submits exactly old admitted work and no new second copy");
    ok(item.copyGate->Signal(1),"release retry oracle gate");const auto av=waitCacheGeometry(item,a,1),bv=waitCacheGeometry(item,b,1);
    checkCacheGeometryBytes(state,item,av,ae);checkCacheGeometryBytes(state,item,bv,be);
    need(item.cache.telemetry().copy.copySubmissions==2,"both retained snapshots eventually submit exactly once after retry");closeCacheGeometry(item);
}
void cacheLeaseProtectedEviction(CacheGeometryState& state)
{
    auto& item=createCacheGeometryCase(state,cacheGeometryConfig(811,1));const auto handle=registerCacheGeometry(item,7001);
    auto source=cacheGeometry(7001,1);need(item.cache.update(handle,source.source())==GeometryCacheCheck::Accepted,"prepare LRU protected geometry");
    const auto view=waitCacheGeometry(item,handle,1);NativeGeometryCacheLease held;NativeGeometryCopyView geometry;
    need(item.cache.acquire(view,item.directKey,held,geometry)==S_OK && item.cache.evictLeastRecent()==GeometryCacheCheck::Protected,
        "unsubmitted acquired lease prevents LRU eviction");
    NativeGeometryCacheView stillReady;need(item.cache.latest(handle,stillReady)==GeometryCacheCheck::Ready && item.cache.telemetry().copy.consumerHolds==1,
        "protected eviction failure preserves exact publication and hold");
    need(item.cache.cancel(held)==S_OK && item.cache.evictLeastRecent()==GeometryCacheCheck::Evicted,"cancel-before-Execute permits safe LRU eviction");
    const auto replacement=registerCacheGeometry(item,7002);need(replacement.slot==handle.slot && replacement.generation>handle.generation,
        "safe eviction reuses logical slot only under a new generation");
    need(item.cache.latest(handle,stillReady)==GeometryCacheCheck::Stale && !stillReady.geometry.vertexBuffer,"evicted old handle cannot alias newly registered identity");
    closeCacheGeometry(item);
}
void cacheDeferredRemovalAndClose(CacheGeometryState& state)
{
    auto& item=createCacheGeometryCase(state,cacheGeometryConfig(812,1));const auto handle=registerCacheGeometry(item,8001);
    auto input=cacheGeometry(8001,1);const auto expected=cacheExpected(input);need(item.cache.update(handle,input.source())==GeometryCacheCheck::Accepted,"stage deferred removal source");
    const auto view=waitCacheGeometry(item,handle,1);state.actual.fixture.blockConsumer(2);
    NativeGeometryCacheLease held;NativeGeometryCopyView geometry;need(item.cache.acquire(view,item.directKey,held,geometry)==S_OK,"acquire before actual deferred DIRECT read");
    auto& bytes=recordGeometryBytes(state.actual,geometry);const auto done=sealCacheGeometry(item,held);const auto before=item.cache.telemetry();
    need(item.cache.remove(handle)==GeometryCacheCheck::Removed,"logical removal accepted while physical DIRECT remains pending");
    NativeGeometryCacheView removed;need(item.cache.latest(handle,removed)==GeometryCacheCheck::Removed && !removed.geometry.vertexBuffer,
        "removed logical identity immediately rejects new views");
    GeometryCacheHandle blocked;need(item.cache.registerResource(8002,blocked)==GeometryCacheCheck::IdentityCapacity && !blocked.valid(),
        "retiring physical generations cannot be reused while their consumer fence is held");
    Com<ID3D12Fence> unrelated;ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&unrelated)),"unrelated close oracle fence");
    ok(unrelated->Signal(done.value),"unrelated equal numeric completion is not owner completion evidence");
    for(unsigned n=0;n<3;++n)
    {
        need(item.cache.closeNonBlocking()==S_FALSE && item.cache.telemetry().copy.residentDestinationBytes==before.copy.residentDestinationBytes &&
            item.cache.telemetry().cpuBytes==before.cpuBytes && item.consumerFence->GetCompletedValue()<done.value,
            "repeated close retains exact DEFAULT buffers and CPU snapshots behind real DIRECT requirement");
    }
    need(item.cache.update(handle,input.source())==GeometryCacheCheck::Closing,"sticky close forbids fresh admission");
    state.actual.fixture.releaseConsumer();need(state.actual.fixture.drain() && waitFence(item.consumerFence.Get(),done.value),"retire exact deferred DIRECT execution");
    checkGeometryBytes(bytes,expected);closeCacheGeometry(item);
    need(item.cache.telemetry().copy.liveVersions==0 && item.cache.telemetry().cpuBytes==0,"safe close finally releases GPU and CPU ownership");
    auto& unsent=createCacheGeometryCase(state,cacheGeometryConfig(813,1));const auto u=registerCacheGeometry(unsent,8101);auto uv=cacheGeometry(8101,1);
    need(unsent.cache.update(u,uv.source())==GeometryCacheCheck::Accepted && unsent.cache.telemetry().copy.copySubmissions==0,
        "unsent close case has no hidden upload or submit");closeCacheGeometry(unsent);
    need(unsent.cache.telemetry().cpuBytes==0,"close-before-pump cancels owned CPU payload without GPU wait");
}
void cacheCopyPendingClose(CacheGeometryState& state)
{
    auto& item=createCacheGeometryCase(state,cacheGeometryConfig(814,1));const auto handle=registerCacheGeometry(item,8201);auto source=cacheGeometry(8201,1);
    ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&item.copyGate)),"separate close COPY gate");
    ok(item.cache.copyQueueForTesting()->Wait(item.copyGate.Get(),1),"block actual COPY before close");
    need(item.cache.update(handle,source.source())==GeometryCacheCheck::Accepted && item.cache.pump(1)==GeometryCacheCheck::Accepted,"submit real geometry behind close COPY gate");
    const auto before=item.cache.telemetry();need(before.copy.uploadBytesInUse>0 && item.cache.closeNonBlocking()==S_FALSE,
        "COPY-pending close retains staging and immutable geometry ownership");
    need(item.cache.telemetry().copy.uploadBytesInUse==before.copy.uploadBytesInUse && item.cache.telemetry().cpuBytes==before.cpuBytes &&
        item.cache.telemetry().copy.residentDestinationBytes==before.copy.residentDestinationBytes,"close retains all CPU/upload/DEFAULT resources until exact COPY completion");
    ok(item.copyGate->Signal(1),"release only independent COPY oracle gate");closeCacheGeometry(item);
}
void cacheDirectAndComputeRetention(CacheGeometryState& state)
{
    auto config=cacheGeometryConfig(816,1);config.copy.maxVersions=2;config.copy.destinationBytes=4*65536;
    auto& item=createCacheGeometryCase(state,config);const auto handle=registerCacheGeometry(item,8301);
    auto source=cacheGeometry(8301,1);const auto expected=cacheExpected(source);
    need(item.cache.update(handle,source.source())==GeometryCacheCheck::Accepted,"stage shared DIRECT/COMPUTE N");
    source.mutateCaller();const auto first=waitCacheGeometry(item,handle,1);
    D3D12_COMMAND_QUEUE_DESC description{};description.Type=D3D12_COMMAND_LIST_TYPE_COMPUTE;
    auto* device=state.actual.fixture.device();
    ok(device->CreateCommandQueue(&description,IID_PPV_ARGS(&item.computeQueue)),"create real independent COMPUTE consumer queue");
    need(item.computeQueue->GetDesc().Type==D3D12_COMMAND_LIST_TYPE_COMPUTE,"actual consumer queue really is COMPUTE");
    ok(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&item.computeFence)),"fresh exclusive COMPUTE consumer fence");
    ok(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&item.computeGate)),"independent test-only COMPUTE gate");
    ok(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&item.computeCleanupFence)),"independent COMPUTE failure-unwind tail fence");
    TimelineKey wrong,computeKey;
    need(FAILED(item.cache.registerConsumerTimeline(QueueKind::Direct,item.computeQueue.Get(),item.computeFence.Get(),wrong)) && !wrong.valid(),
        "wrong physical queue kind is rejected before any consumer Execute");
    need(item.cache.registerConsumerTimeline(QueueKind::Compute,item.computeQueue.Get(),item.computeFence.Get(),computeKey)==S_OK &&
        computeKey.kind==QueueKind::Compute && computeKey.deviceEpoch==item.directKey.deviceEpoch && computeKey.identity!=item.directKey.identity,
        "real COMPUTE queue receives its own exact fence-bound timeline identity");
    NativeGeometryCacheLease rejected;NativeGeometryCopyView empty;
    auto wrongEpoch=computeKey;++wrongEpoch.deviceEpoch;
    need(FAILED(item.cache.acquire(first,wrongEpoch,rejected,empty)) && !rejected.geometry.valid() && !empty.vertexBuffer,
        "wrong COMPUTE epoch cannot acquire geometry before Execute");
    auto wrongKind=computeKey;wrongKind.kind=QueueKind::Direct;
    need(FAILED(item.cache.acquire(first,wrongKind,rejected,empty)) && !rejected.geometry.valid() && !empty.vertexBuffer,
        "same fence identity with wrong timeline kind cannot acquire before Execute");
    NativeGeometryCacheLease directLease,computeLease;NativeGeometryCopyView directView,computeView;
    need(item.cache.acquire(first,item.directKey,directLease,directView)==S_OK &&
        item.cache.acquire(first,computeKey,computeLease,computeView)==S_OK &&
        directView.vertexBuffer==computeView.vertexBuffer && directView.indexBuffer==computeView.indexBuffer,
        "two actual consumer timelines hold exactly the same immutable DEFAULT VB and IB");
    state.actual.fixture.blockConsumer(3);ok(item.computeQueue->Wait(item.computeGate.Get(),1),"block COMPUTE independently of DIRECT");
    auto& directBytes=recordGeometryBytes(state.actual,directView);const auto directDone=sealCacheGeometry(item,directLease);
    auto owned=std::make_unique<GeometryFrame>();auto& computeBytes=*owned;state.actual.frames.push_back(std::move(owned));
    ok(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COMPUTE,IID_PPV_ARGS(&computeBytes.allocator)),"real COMPUTE copy allocator");
    ok(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_COMPUTE,computeBytes.allocator.Get(),nullptr,
        IID_PPV_ARGS(&computeBytes.list)),"real COMPUTE copy list");
    computeBytes.readbackBytes=expected.totalBytes();computeBytes.readback=geometryBuffer(device,expected.totalBytes(),
        D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
    computeBytes.list->CopyBufferRegion(computeBytes.readback.Get(),0,computeView.vertexBuffer,0,expected.vertexBytes());
    computeBytes.list->CopyBufferRegion(computeBytes.readback.Get(),expected.vertexBytes(),computeView.indexBuffer,0,expected.indexBytes());
    ok(computeBytes.list->Close(),"close real COMPUTE byte-copy list");ID3D12CommandList* lists[]{computeBytes.list.Get()};
    item.computeQueue->ExecuteCommandLists(1,lists);CompletionPoint computeDone;
    need(item.cache.seal(computeLease,computeDone)==S_OK && computeDone.timeline==computeKey &&
        directDone.value==1 && computeDone.value==directDone.value,"both physical consumer fences deliberately use equal numeric value one");
    auto newer=cacheGeometry(8301,2,1);const auto nextExpected=cacheExpected(newer);
    need(item.cache.update(handle,newer.source())==GeometryCacheCheck::Accepted,"stage N+1 while both consumers retain N");
    newer.mutateCaller();const auto next=waitCacheGeometry(item,handle,2);
    need(next.logicalRevision==2 && item.consumerFence->GetCompletedValue()<directDone.value &&
        item.computeFence->GetCompletedValue()<computeDone.value,"N+1 COPY completes while both actual consumer queues remain blocked");
    state.actual.fixture.releaseConsumer();need(state.actual.fixture.drain() && waitFence(item.consumerFence.Get(),directDone.value),
        "complete only actual DIRECT consumer before COMPUTE");
    cacheProgress(item.cache.pump(1));const auto pending=item.cache.telemetry();
    need(item.computeFence->GetCompletedValue()<computeDone.value && pending.copy.liveVersions==2 &&
        pending.copy.uploadBytesInUse==0 && pending.cpuBytes==expected.totalBytes()+nextExpected.totalBytes(),
        "DIRECT completion cannot retire N while real COMPUTE remains pending; COPY staging is reusable");
    Com<ID3D12Fence> irrelevant;ok(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&irrelevant)),"unrelated equal-value fence");
    ok(irrelevant->Signal(computeDone.value),"signal only unrelated physical fence to equal numeric completion");
    for(unsigned attempt=0;attempt<3;++attempt)
    {
        cacheProgress(item.cache.pump(1));const auto retained=item.cache.telemetry();
        need(retained.copy.liveVersions==pending.copy.liveVersions && retained.cpuBytes==pending.cpuBytes &&
            item.computeFence->GetCompletedValue()<computeDone.value,"unrelated equal numeric fence cannot release COMPUTE-owned N");
    }
    auto third=cacheGeometry(8301,3,2);const auto thirdExpected=cacheExpected(third);
    need(item.cache.update(handle,third.source())==GeometryCacheCheck::Accepted && item.cache.pump(1)==GeometryCacheCheck::VersionsFull,
        "N+2 receives version backpressure until last actual consumer of N completes");
    NativeGeometryCacheView stillReady;
    need(item.cache.latest(handle,stillReady)==GeometryCacheCheck::Ready && stillReady.logicalRevision==2,
        "COMPUTE pressure preserves public N+1 without changing the ready version");
    ok(item.computeGate->Signal(1),"release only the independent COMPUTE test gate");
    need(waitFence(item.computeFence.Get(),computeDone.value),"observe completion of exact COMPUTE consumer fence");
    checkGeometryBytes(directBytes,expected);checkGeometryBytes(computeBytes,expected);
    const auto latest=waitCacheGeometry(item,handle,3);checkCacheGeometryBytes(state,item,latest,thirdExpected);
    const auto final=item.cache.telemetry();
    need(final.copy.liveVersions==1 && final.cpuBytes==thirdExpected.totalBytes() && final.copy.copySubmissions==3 &&
        final.copy.uploadBytesInUse==0,"last COMPUTE completion releases old versions and budgets so N+2 progresses");
    closeCacheGeometry(item);need(item.cache.telemetry().cpuBytes==0 && item.cache.telemetry().copy.liveVersions==0,
        "dual-consumer cache closes without CPU or destination ownership left");
    auto& proof=state.multiConsumer;proof.directIdentity=item.directKey.identity;proof.computeIdentity=computeKey.identity;
    proof.directValue=directDone.value;proof.computeValue=computeDone.value;proof.pendingVersions=pending.copy.liveVersions;
    proof.pendingCpuBytes=pending.cpuBytes;proof.finalVersions=final.copy.liveVersions;proof.finalCpuBytes=final.cpuBytes;
    proof.finalCopySubmissions=final.copy.copySubmissions;proof.completed=true;
}

void cacheUncertainExecution(CacheGeometryState& state)
{
    auto& item=createCacheGeometryCase(state,cacheGeometryConfig(815,1));const auto handle=registerCacheGeometry(item,9001);auto source=cacheGeometry(9001,1);const auto expected=cacheExpected(source);
    need(item.cache.update(handle,source.source())==GeometryCacheCheck::Accepted,"stage uncertain-execution version");const auto view=waitCacheGeometry(item,handle,1);
    NativeGeometryCacheLease held;NativeGeometryCopyView geometry;need(item.cache.acquire(view,item.directKey,held,geometry)==S_OK,"reserve physical buffers before uncertain Execute");
    auto& bytes=recordGeometryBytes(state.actual,geometry);item.cache.poisonUncertainSubmission(E_FAIL);CompletionPoint none;
    need(FAILED(item.cache.seal(held,none)) && !none.valid() && FAILED(item.cache.cancel(held)),"uncertain execution cannot be relabeled successful seal or safe cancellation");
    const auto poisoned=item.cache.telemetry();need(poisoned.poisoned && poisoned.copy.liveVersions==1 && poisoned.cpuBytes==expected.totalBytes() &&
        FAILED(item.cache.closeNonBlocking()),"poison conservatively retains whole immutable CPU/GPU owner");
    need(state.actual.fixture.drain(),"test-only independent tail drain retires actual readback execution");checkGeometryBytes(bytes,expected);
    need(FAILED(item.cache.closeNonBlocking()) && item.cache.telemetry().copy.liveVersions==poisoned.copy.liveVersions &&
        item.cache.telemetry().cpuBytes==poisoned.cpuBytes,"unrelated successful tail completion never clears uncertain owner poison");
    state.poisonedOwnerRetained=true;
}
}

int main(int argc,char** argv)
{
    std::filesystem::path output;bool gbv=false;
    for(int n=1;n<argc;++n)
    {
        const std::string arg=argv[n];
        if(arg=="--output" && n+1<argc)output=std::filesystem::u8path(argv[++n]);
        else if(arg=="--gpu-validation")gbv=true;else return 2;
    }
    if(output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path()))return 2;
    std::string adapter,failure,status="FAIL";int code=1;unsigned warnings=0,imageOracles=0,identities=0;
    CacheGeometryDiagnostics diagnostics;bool retained=false;CacheMultiConsumerEvidence multiConsumer;
    try
    {
        CacheGeometryOwner owner;auto& state=owner.get();
        if(!state.actual.fixture.initialize(gbv,adapter))
        {status="NOT_RUN";code=77;failure="Required hardware/debug/validation unavailable";}
        else
        {
            createGeometryPipeline(state.actual);cacheUnchangedAndLogicalValidation(state);cacheVersionsAndDirectRetention(state);
            cacheLatestWins(state);cacheSequentialIdentities(state);cacheCpuAndJobBudgets(state);cacheDestinationAndStagingBudgets(state);
            cachePartialAdmissionRetry(state);cacheLeaseProtectedEviction(state);cacheDeferredRemovalAndClose(state);cacheCopyPendingClose(state);
            cacheDirectAndComputeRetention(state);cacheUncertainExecution(state);diagnostics=cacheGeometryDiagnostics(state.actual.fixture.info());warnings=checkDebug(state.actual.fixture.info());
            need(diagnostics.warnings==warnings && diagnostics.errors==0 && diagnostics.corruptions==0 && diagnostics.discarded==0 && diagnostics.overflow==0,
                "all actual validation messages are classified without suppression or discarded evidence");
            need(state.imageOracles==3 && state.sequentialIdentities==96 && state.poisonedOwnerRetained && state.multiConsumer.completed,"all nonvacuous cache oracles executed before PASS");
            imageOracles=state.imageOracles;identities=state.sequentialIdentities;retained=true;multiConsumer=state.multiConsumer;owner.quarantine();status="PASS";code=0;
        }
    }
    catch(const std::exception& error){failure=error.what();}
    const std::string passed=code==0?"true":"false";
    const std::string report="{\"schema\":\"firedodo-f1-geometry-cache-gpu-v1\",\"status\":"+quote(status)+
        ",\"adapter\":"+quote(adapter)+",\"checks\":"+std::to_string(checks)+",\"gpu_validation\":"+(gbv?"true":"false")+
        ",\"failure\":"+quote(failure)+",\"validation_warnings\":"+std::to_string(warnings)+",\"validation_diagnostics\":"+diagnostics.json()+
        ",\"default_vertex_r32_index_byte_oracle\":"+passed+",\"indexed_draw_matches_legacy_upload\":"+passed+
        ",\"indexed_draw_oracles\":"+std::to_string(imageOracles)+",\"sequential_logical_identities\":"+std::to_string(identities)+
        ",\"caller_storage_mutated_after_update\":"+passed+",\"unchanged_zero_extra_copy\":"+passed+
        ",\"higher_logical_revision_not_collapsed\":"+passed+",\"unsent_latest_wins\":"+passed+
        ",\"old_n_direct_retention_during_n_plus_1_publication\":"+passed+",\"monotonic_physical_slot_revision_across_generations\":"+passed+
        ",\"typed_cpu_jobs_staging_resident_version_budgets\":"+passed+",\"partial_admission_retry_respects_job_budget\":"+passed+
        ",\"acquired_leases_protect_lru\":"+passed+",\"copy_and_direct_deferred_close\":"+passed+
        ",\"poisoned_owner_quarantined\":"+(retained?"true":"false")+
        ",\"direct_compute_multi_consumer\":"+multiConsumer.json()+
        ",\"viewer_executed\":false,\"viewer_geometry_integrated\":false,\"performance_qualified\":false,"
        "\"scope\":\"Standalone reusable geometry cache with actual DEFAULT indexed GPU draw and DIRECT plus COMPUTE buffer-copy consumers; no viewer/bridge activation, compute shader execution or device-removal injection\"}\n";
    try{writeNew(output,report);}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
    std::cout<<report;return code;
}
