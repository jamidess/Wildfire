// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Standalone immutable VB/R32-IB COPY ownership and indexed-draw oracle.
// Reuse only the headless fixture helpers; its renamed main is never invoked.
#define FIREDODO_GEOMETRY_COPY_TEST_HOOKS
#define main firedodo_geometry_reference_fixture_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main
#include "../firedodo_native_geometry_copy_queue.h"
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
struct GeometryCase
{
    NativeGeometryCopyQueue queue;
    Com<ID3D12Fence> consumerFence,copyGate;
    TimelineKey directKey{};
    bool created=false;
};
struct GeometryState
{
    Fixture fixture;
    Com<ID3D12RootSignature> root;
    Com<ID3D12PipelineState> pipeline;
    std::vector<std::unique_ptr<GeometryCase>> cases;
    std::vector<std::unique_ptr<GeometryFrame>> frames;
    bool poisonedOwnerRetained=false;
};
class GeometryOwner
{
    std::unique_ptr<GeometryState> state=std::make_unique<GeometryState>();
public:
    GeometryState& get() { return *state; }
    bool close() noexcept
    {
        if(!state)return true;
        for(auto& item:state->cases)if(item->copyGate && FAILED(item->copyGate->Signal(1)))return false;
        if(!state->fixture.releaseGateNoThrow() || !state->fixture.drain())return false;
        const auto start=GetTickCount64();
        for(auto& item:state->cases)while(item->created)
        {
            const auto hr=item->queue.closeNonBlocking();
            if(hr==S_OK){item->created=false;break;}
            if(FAILED(hr)||GetTickCount64()-start>=5000)return false;
            Sleep(1);
        }
        return true;
    }
    void quarantine() noexcept { (void)state.release(); }
    ~GeometryOwner(){if(!close())quarantine();}
};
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
GeometrySnapshot makeGeometry(std::uint64_t resource,std::uint64_t revision,bool newer=false)
{
    std::array<GeometryVertex,3> vertices{{
        {{-.75f,-.75f,.5f},{1.f,.125f,.25f,1.f}},
        {{0.f,.75f,.5f},{.25f,1.f,.125f,1.f}},
        {{.75f,-.75f,.5f},{.125f,.25f,1.f,1.f}}}};
    if(newer)for(auto& vertex:vertices){vertex.position[0]*=.5f;vertex.color[0]=.0625f;vertex.color[2]=.875f;}
    std::array<std::uint32_t,3> indices{{0,1,2}};
    GeometrySnapshotSource source;source.resource=resource;source.revision=revision;
    source.vertices=reinterpret_cast<const std::uint8_t*>(vertices.data());source.vertexBytes=sizeof(vertices);
    source.vertexStride=sizeof(GeometryVertex);source.indices=indices.data();source.indexCount=indices.size();
    GeometrySnapshot result;
    need(GeometrySnapshot::capture(source,result)==GeometrySnapshotCheck::Ready,"capture immutable indexed CPU snapshot");
    const auto expectedVertices=vertices;const auto expectedIndices=indices;
    std::memset(vertices.data(),0,sizeof(vertices));indices.fill(2);
    need(std::memcmp(result.vertexData(),expectedVertices.data(),sizeof(vertices))==0 &&
        std::memcmp(result.indexData(),expectedIndices.data(),sizeof(indices))==0,
        "caller mutation after capture cannot alter snapshot vertex or index payload");
    return result;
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
NativeGeometryCopyConfig geometryConfig(std::uint64_t epoch=501)
{
    NativeGeometryCopyConfig config;config.deviceEpoch=epoch;config.slotCount=1;
    config.uploadBytes=4096;config.destinationBytes=8*65536;config.maxVersions=4;return config;
}
GeometryCase& createGeometryCase(GeometryState& state,const NativeGeometryCopyConfig& config,
    bool registerDirect=true)
{
    auto owned=std::make_unique<GeometryCase>();auto& item=*owned;
    state.cases.push_back(std::move(owned));
    need(item.queue.create(state.fixture.device(),config)==S_OK,"create independent bounded geometry COPY owner");
    item.created=true;
    need(item.queue.telemetry().actualCopyQueueType,"geometry upload uses actual COPY command queue");
    need(item.queue.copyTimeline().valid() && item.queue.copyTimeline().kind==QueueKind::Copy &&
        item.queue.copyTimeline().deviceEpoch==config.deviceEpoch && item.queue.copyTimeline().identity>2,
        "geometry COPY timeline is minted outside fixed texture identities");
    if(registerDirect)
    {
        ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&item.consumerFence)),
            "fresh exclusive geometry consumer completion fence");
        need(item.queue.registerConsumerTimeline(QueueKind::Direct,state.fixture.direct(),
            item.consumerFence.Get(),item.directKey)==S_OK,"register exact DIRECT queue and fresh exclusive fence");
        need(item.directKey.valid() && item.directKey.kind==QueueKind::Direct &&
            item.directKey.deviceEpoch==config.deviceEpoch && item.directKey.identity>2 &&
            item.directKey.identity!=item.queue.copyTimeline().identity,
            "DIRECT and COPY use distinct owner-minted timeline identities");
    }
    return item;
}
void closeGeometryCase(GeometryCase& item)
{
    const auto start=GetTickCount64();
    for(;;)
    {
        const auto hr=item.queue.closeNonBlocking();
        if(hr==S_OK){item.created=false;return;}
        need(hr==S_FALSE,"close retains uncertain work without converting failure into completion");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("geometry test-only close deadline");
        Sleep(1);
    }
}
NativeGeometryCopyView waitGeometryReady(GeometryCase& item,NativeGeometryCopyTicket ticket)
{
    const auto start=GetTickCount64();
    for(;;)
    {
        ok(item.queue.poll(),"poll actual geometry COPY completion");NativeGeometryCopyView out;
        const auto hr=item.queue.ready(ticket,out);
        if(hr==S_OK)return out;
        need(hr==S_FALSE && !out.vertexBuffer && !out.indexBuffer,"pending geometry cannot expose DEFAULT views");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("geometry COPY test-only completion deadline");
        Sleep(1);
    }
}
void checkGeometryView(const NativeGeometryCopyView& view,const GeometrySnapshot& expected,
    const TimelineKey& copyKey)
{
    need(view.vertexBuffer && view.indexBuffer,"published view includes both actual DEFAULT destinations");
    D3D12_HEAP_PROPERTIES vertexHeap{},indexHeap{};
    ok(view.vertexBuffer->GetHeapProperties(&vertexHeap,nullptr),"inspect actual VB heap");
    ok(view.indexBuffer->GetHeapProperties(&indexHeap,nullptr),"inspect actual IB heap");
    need(vertexHeap.Type==D3D12_HEAP_TYPE_DEFAULT && indexHeap.Type==D3D12_HEAP_TYPE_DEFAULT,
        "both immutable GPU destinations use DEFAULT heaps");
    need(view.vertexView.BufferLocation==view.vertexBuffer->GetGPUVirtualAddress() &&
        view.vertexView.SizeInBytes==expected.vertexBytes() && view.vertexView.StrideInBytes==expected.vertexStride(),
        "VBV addresses exact DEFAULT resource with captured size and stride");
    need(view.indexView.BufferLocation==view.indexBuffer->GetGPUVirtualAddress() &&
        view.indexView.SizeInBytes==expected.indexBytes() && view.indexView.Format==DXGI_FORMAT_R32_UINT,
        "IBV addresses exact DEFAULT resource with R32 index format and size");
    need(view.vertexCount==expected.vertexCount() && view.indexCount==expected.indexCount() &&
        view.vertexStride==expected.vertexStride(),"view preserves immutable vertex/index counts and stride");
    need(view.copyCompletion.valid() && view.copyCompletion.timeline==copyKey,
        "view publication carries exact minted COPY completion identity");
}
void geometryIdentityAndCancellation(GeometryState& state)
{
    const auto config=geometryConfig();
    auto& first=createGeometryCase(state,config);auto& second=createGeometryCase(state,config);
    const auto oldCopy=first.queue.copyTimeline(),oldDirect=first.directKey;
    need(oldCopy!=second.queue.copyTimeline() && oldDirect!=second.directKey,
        "two live geometry owners in one epoch mint distinct COPY and DIRECT identities");
    TimelineKey rejected;
    need(FAILED(second.queue.registerConsumerTimeline(QueueKind::Direct,state.fixture.direct(),
        first.consumerFence.Get(),rejected)) && !rejected.valid(),
        "same physical completion fence cannot be registered by two live geometry owners");
    need(FAILED(first.queue.registerConsumerTimeline(QueueKind::Direct,state.fixture.direct(),
        first.consumerFence.Get(),rejected)),"same owner cannot register the same physical fence under another identity");
    Com<ID3D12CommandQueue> alternate;D3D12_COMMAND_QUEUE_DESC alternateDesc{};
    alternateDesc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    ok(state.fixture.device()->CreateCommandQueue(&alternateDesc,IID_PPV_ARGS(&alternate)),"independent physical DIRECT queue");
    need(FAILED(second.queue.registerConsumerTimeline(QueueKind::Direct,alternate.Get(),
        first.consumerFence.Get(),rejected)),"completion fence cannot be rebound to another actual DIRECT queue");
    Com<ID3D12Fence> fresh;
    ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fresh)),"fresh kind-mismatch fence");
    need(FAILED(first.queue.registerConsumerTimeline(QueueKind::Compute,state.fixture.direct(),fresh.Get(),rejected)),
        "declared COMPUTE cannot bind an actual DIRECT command queue");
    need(FAILED(first.queue.registerConsumerTimeline(QueueKind::Copy,state.fixture.direct(),fresh.Get(),rejected)),
        "consumer cannot claim the producer COPY kind");
    const auto source=makeGeometry(100,1);NativeGeometryCopyTicket ticket;NativeGeometryCopyView view;
    need(first.queue.enqueue(source,ticket)==S_OK,"stage immutable geometry before cancellation");
    need(first.queue.ready(ticket,view)==S_FALSE && !view.vertexBuffer,"unsubmitted geometry remains unpublished");
    need(first.queue.cancel(ticket)==S_OK && first.queue.telemetry().queuedJobs==0 &&
        first.queue.telemetry().liveVersions==0 && first.queue.telemetry().residentDestinationBytes==0,
        "cancel before COPY submit returns staging and both DEFAULT destinations");
    need(FAILED(first.queue.ready(ticket,view)),"cancelled ticket serial cannot alias reused slot");
    need(FAILED(first.queue.enqueue(source,ticket)),"cancelled resource revision high-watermark cannot regress");
    closeGeometryCase(first);
    auto& third=createGeometryCase(state,config,false);
    TimelineKey rebound;
    need(third.queue.registerConsumerTimeline(QueueKind::Direct,state.fixture.direct(),first.consumerFence.Get(),rebound)==S_OK,
        "a closed owner releases its fresh zero fence binding");
    need(rebound!=oldDirect && rebound!=second.directKey && third.queue.copyTimeline()!=oldCopy,
        "close never recycles old fence or COPY identities within the same epoch");
    closeGeometryCase(second);closeGeometryCase(third);
}
void geometryDrawVersionsAndDirectRetention(GeometryState& state)
{
    auto config=geometryConfig(502);config.maxVersions=2;
    auto& item=createGeometryCase(state,config);const auto old=makeGeometry(200,1),newer=makeGeometry(200,2,true);
    auto offered=old;NativeGeometryCopyTicket first,next,overflow;NativeGeometryCopyView view;
    need(item.queue.enqueue(offered,first)==S_OK,"stage first indexed immutable geometry revision");offered={};
    need(item.queue.enqueue(newer,overflow)==S_FALSE && !overflow.valid(),"full staging slot applies bounded admission");
    need(FAILED(item.queue.submitPending(0)) && item.queue.telemetry().copySubmissions==0,
        "zero-job request cannot bypass admission or execute queued geometry");
    need(item.queue.submitPending(1)==S_OK,"submit real geometry COPY commands");
    const auto oldView=waitGeometryReady(item,first);checkGeometryView(oldView,old,item.queue.copyTimeline());
    auto stale=first;++stale.deviceEpoch;
    need(FAILED(item.queue.ready(stale,view)),"wrong epoch cannot expose another epoch's DEFAULT geometry");
    auto foreign=first;++foreign.owner;
    need(FAILED(item.queue.ready(foreign,view)),"wrong owner cannot borrow matching geometry serial");
    NativeGeometryCopyLease lease;
    auto wrongKey=item.directKey;++wrongKey.identity;
    need(FAILED(item.queue.acquire(first,wrongKey,lease,view)) && !lease.valid(),
        "unregistered fence identity cannot acquire a geometry consumer lease");
    need(item.queue.acquire(first,item.directKey,lease,view)==S_OK,"reserve geometry before any DIRECT recording");
    auto forged=lease;++forged.timeline.identity;CompletionPoint unused;
    need(FAILED(item.queue.seal(forged,unused)) && !unused.valid(),"forged lease fence identity cannot signal completion");
    need(FAILED(item.queue.cancel(forged)),"forged lease cannot release genuine geometry reservation");
    need(item.queue.cancel(lease)==S_OK && FAILED(item.queue.cancel(lease)),"cancel unexecuted DIRECT reservation exactly once");
    need(item.queue.acquire(first,item.directKey,lease,view)==S_OK,"acquire real DEFAULT bytes before readback recording");
    auto& bytes=recordGeometryBytes(state,view);CompletionPoint bytesDone;
    need(item.queue.seal(lease,bytesDone)==S_OK,"seal only after actual DIRECT byte-copy Execute");
    need(state.fixture.drain() && waitFence(item.consumerFence.Get(),bytesDone.value),"bounded byte-oracle DIRECT drain");
    checkGeometryBytes(bytes,old);ok(item.queue.poll(),"poll first byte oracle completion");
    state.fixture.blockConsumer(1);
    need(item.queue.acquire(first,item.directKey,lease,view)==S_OK,"acquire old revision before blocked indexed draw");
    auto& oldDraw=recordGeometryDraw(state,&view,old);CompletionPoint oldDone;
    need(item.queue.seal(lease,oldDone)==S_OK,"seal real blocked indexed draw of N");
    auto& oldControl=recordGeometryDraw(state,nullptr,old);
    need(item.queue.enqueue(newer,next)==S_OK,"COPY staging is reusable while old DIRECT destination remains held");
    need(item.queue.latestReady(old.resource(),view)==S_OK && view.ticket.serial==first.serial,
        "N remains latest published while N+1 is merely staged");
    need(item.queue.submitPending(1)==S_OK,"submit immutable geometry N+1");
    const auto newView=waitGeometryReady(item,next);checkGeometryView(newView,newer,item.queue.copyTimeline());
    need(item.queue.latestReady(old.resource(),view)==S_OK && view.ticket.serial==next.serial,
        "N+1 becomes latest only after actual COPY completion");
    need(item.consumerFence->GetCompletedValue()<oldDone.value,"COPY progresses independently of blocked DIRECT consumers");
    need(item.queue.telemetry().uploadBytesInUse==0 && item.queue.telemetry().uploadSlotReuses>=1 &&
        item.queue.telemetry().liveVersions==2,"COPY completion retires staging while N and N+1 DEFAULT buffers coexist");
    need(item.queue.acquire(next,item.directKey,lease,view)==S_OK,"acquire N+1 bytes on same actual consumer queue");
    auto& newBytes=recordGeometryBytes(state,view);CompletionPoint newBytesDone;
    need(item.queue.seal(lease,newBytesDone)==S_OK,"seal N+1 byte readback behind DIRECT gate");
    need(item.queue.acquire(next,item.directKey,lease,view)==S_OK,"acquire N+1 before indexed draw");
    auto& newDraw=recordGeometryDraw(state,&view,newer);CompletionPoint newDone;
    need(item.queue.seal(lease,newDone)==S_OK,"seal blocked N+1 indexed draw");
    auto& newControl=recordGeometryDraw(state,nullptr,newer);
    need(item.queue.enqueue(makeGeometry(200,3),overflow)==S_FALSE && !overflow.valid(),
        "live old destinations enforce version budget despite free COPY staging");
    need(item.queue.retire(first)==S_FALSE,"retiring N cannot release its still-blocked DIRECT buffers");
    const auto resident=item.queue.telemetry().residentDestinationBytes;
    for(unsigned retry=0;retry<3;++retry)
        need(item.queue.closeNonBlocking()==S_FALSE && item.queue.telemetry().residentDestinationBytes==resident,
            "repeated close retains both DEFAULT pairs until exact DIRECT completion");
    need(item.queue.ready(next,view)==S_FALSE && !view.vertexBuffer && !view.indexBuffer,
        "closing geometry owner rejects new borrowed views");
    need(FAILED(item.queue.enqueue(makeGeometry(201,1),overflow)),"closing owner rejects fresh geometry admission");
    state.fixture.releaseConsumer();need(state.fixture.drain() && waitFence(item.consumerFence.Get(),newDone.value),
        "release separate DIRECT gate and drain actual sealed consumers");
    checkGeometryBytes(newBytes,newer);checkGeometryDraw(oldDraw,oldControl);checkGeometryDraw(newDraw,newControl);
    need(geometryImage(oldDraw)!=geometryImage(newDraw),"N and N+1 rendered images differ so revision oracle is nonvacuous");
    closeGeometryCase(item);
    need(item.queue.telemetry().liveVersions==0 && item.queue.telemetry().residentDestinationBytes==0,
        "successful close finally releases all DEFAULT destinations");
}
void geometryCopyGateAndClose(GeometryState& state)
{
    auto& item=createGeometryCase(state,geometryConfig(503));
    ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&item.copyGate)),"separate test-only COPY gate");
    auto* copy=item.queue.copyQueueForTesting();need(copy && copy->GetDesc().Type==D3D12_COMMAND_LIST_TYPE_COPY,"test hook borrows actual COPY queue");
    ok(copy->Wait(item.copyGate.Get(),1),"block actual COPY queue with separate gate");
    NativeGeometryCopyTicket ticket,overflow;NativeGeometryCopyView view;
    need(item.queue.enqueue(makeGeometry(300,1),ticket)==S_OK && item.queue.submitPending(1)==S_OK,
        "submit geometry behind deterministic COPY gate");
    ok(item.queue.poll(),"poll held COPY without CPU waiting");
    need(item.queue.ready(ticket,view)==S_FALSE && item.queue.telemetry().inFlightCopies==1 &&
        item.queue.telemetry().uploadBytesInUse>0,"held COPY cannot publish or release staging early");
    need(item.queue.enqueue(makeGeometry(301,1),overflow)==S_FALSE,"submitted occupied COPY slot enforces backpressure");
    const auto resident=item.queue.telemetry().residentDestinationBytes;
    need(item.queue.closeNonBlocking()==S_FALSE && item.queue.telemetry().residentDestinationBytes==resident &&
        item.queue.telemetry().uploadBytesInUse>0,"close retains upload arena and DEFAULT destinations behind COPY gate");
    Com<ID3D12Fence> unrelated;
    ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&unrelated)),"unrelated test fence");
    ok(unrelated->Signal(1),"signal only unrelated test-owned fence");
    need(item.queue.closeNonBlocking()==S_FALSE,"equal value on an unrelated physical fence is no COPY completion evidence");
    ok(item.copyGate->Signal(1),"release only the separate COPY test gate");closeGeometryCase(item);
    need(item.queue.telemetry().uploadBytesInUse==0 && item.queue.telemetry().liveVersions==0,
        "retired COPY finally permits close and bounded staging release");
}
void geometryAdmissionBudgets(GeometryState& state)
{
    const auto source=makeGeometry(400,1);auto* device=state.fixture.device();
    const auto vertex=geometryBufferDesc(source.vertexBytes()),indices=geometryBufferDesc(source.indexBytes());
    const auto allocated=device->GetResourceAllocationInfo(0,1,&vertex).SizeInBytes+
        device->GetResourceAllocationInfo(0,1,&indices).SizeInBytes;
    auto config=geometryConfig(504);config.destinationBytes=allocated;config.maxVersions=4;
    auto& item=createGeometryCase(state,config);NativeGeometryCopyTicket ticket,overflow;
    need(item.queue.enqueue(source,ticket)==S_OK && item.queue.submitPending(1)==S_OK,"admit geometry within exact physical byte budget");
    (void)waitGeometryReady(item,ticket);
    need(item.queue.telemetry().residentDestinationBytes==allocated && item.queue.telemetry().uploadBytesInUse==0,
        "destination budget counts both actual resource allocations independently of freed staging");
    need(item.queue.enqueue(makeGeometry(401,1),overflow)==S_FALSE && !overflow.valid(),
        "resident byte budget rejects second version while version slots remain free");
    need(item.queue.retire(ticket)==S_OK,"unconsumed completed geometry can retire immediately");
    need(item.queue.enqueue(makeGeometry(401,1),overflow)==S_OK,"actual retirement restores destination byte capacity");
    need(item.queue.cancel(overflow)==S_OK,"cancel newly queued geometry before execution");
    std::vector<GeometryVertex> large(200);const std::array<std::uint32_t,3> index{{0,1,2}};
    GeometrySnapshotSource input{402,1,reinterpret_cast<const std::uint8_t*>(large.data()),
        large.size()*sizeof(GeometryVertex),sizeof(GeometryVertex),index.data(),index.size()};
    GeometrySnapshot tooLarge;need(GeometrySnapshot::capture(input,tooLarge)==GeometrySnapshotCheck::Ready,"large source remains valid CPU geometry");
    need(FAILED(item.queue.enqueue(tooLarge,overflow)) && !overflow.valid() && item.queue.telemetry().liveVersions==0,
        "source larger than one bounded upload slot is rejected before allocation");
    closeGeometryCase(item);
    config=geometryConfig(505);config.slotCount=2;config.uploadBytes=8192;
    auto& jobs=createGeometryCase(state,config);NativeGeometryCopyTicket a,b;NativeGeometryCopyView pending;
    need(jobs.queue.enqueue(makeGeometry(410,1),a)==S_OK && jobs.queue.enqueue(makeGeometry(411,1),b)==S_OK,
        "two bounded slots may stage independent immutable geometry");
    need(jobs.queue.submitPending(1)==S_OK && jobs.queue.telemetry().copySubmissions==1 &&
        jobs.queue.telemetry().queuedJobs==1,"one-job submit cap leaves second geometry unsubmitted");
    (void)waitGeometryReady(jobs,a);
    need(jobs.queue.ready(b,pending)==S_FALSE && !pending.vertexBuffer,"unsubmitted second slot never becomes ready by unrelated COPY progress");
    need(jobs.queue.submitPending(1)==S_OK,"next bounded submission admits second geometry");
    (void)waitGeometryReady(jobs,b);closeGeometryCase(jobs);
}
void geometryUncertainExecution(GeometryState& state)
{
    auto& item=createGeometryCase(state,geometryConfig(506));const auto source=makeGeometry(500,1);
    NativeGeometryCopyTicket ticket;need(item.queue.enqueue(source,ticket)==S_OK && item.queue.submitPending(1)==S_OK,
        "prepare geometry for conservative uncertain-execution handling");
    (void)waitGeometryReady(item,ticket);NativeGeometryCopyLease lease;NativeGeometryCopyView view;
    need(item.queue.acquire(ticket,item.directKey,lease,view)==S_OK,"acquire before external execution that becomes uncertain");
    auto& bytes=recordGeometryBytes(state,view);
    item.queue.poisonUncertainSubmission(E_FAIL);CompletionPoint signal;
    need(FAILED(item.queue.seal(lease,signal)) && !signal.valid(),"uncertain Execute cannot manufacture consumer completion");
    need(FAILED(item.queue.cancel(lease)),"cancel cannot convert uncertain execution into a release authorization");
    need(FAILED(item.queue.closeNonBlocking()) && item.queue.telemetry().poisoned && item.queue.telemetry().liveVersions==1,
        "poison keeps whole geometry owner and DEFAULT destinations retained");
    need(state.fixture.drain(),"test-owned tail fence proves physical test execution finished");checkGeometryBytes(bytes,source);
    need(FAILED(item.queue.closeNonBlocking()) && item.queue.telemetry().liveVersions==1,
        "unrelated successful tail drain never clears poisoned owner evidence");
    state.poisonedOwnerRetained=true;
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
    std::string adapter,failure,status="FAIL";int code=1;unsigned warnings=0;
    bool retained=false;
    try
    {
        GeometryOwner owner;auto& state=owner.get();
        if(!state.fixture.initialize(gbv,adapter))
        {status="NOT_RUN";code=77;failure="Required hardware/debug/validation unavailable";}
        else
        {
            createGeometryPipeline(state);geometryIdentityAndCancellation(state);
            geometryDrawVersionsAndDirectRetention(state);geometryCopyGateAndClose(state);
            geometryAdmissionBudgets(state);geometryUncertainExecution(state);
            warnings=checkDebug(state.fixture.info());
            need(state.poisonedOwnerRetained,"expected poison state is retained rather than destructed");
            retained=true;owner.quarantine();status="PASS";code=0;
        }
    }
    catch(const std::exception& error){failure=error.what();}
    const std::string report="{\"schema\":\"firedodo-f1-geometry-copy-gpu-v1\",\"status\":"+quote(status)+
        ",\"adapter\":"+quote(adapter)+",\"checks\":"+std::to_string(checks)+",\"gpu_validation\":"+(gbv?"true":"false")+
        ",\"failure\":"+quote(failure)+",\"validation_warnings\":"+std::to_string(warnings)+
        ",\"default_vertex_r32_index_byte_oracle\":"+(code==0?"true":"false")+
        ",\"indexed_draw_matches_legacy_upload\":"+(code==0?"true":"false")+
        ",\"indexed_draw_oracles\":"+(code==0?"2":"0")+
        ",\"caller_storage_mutated_after_capture\":"+(code==0?"true":"false")+
        ",\"independent_copy_staging_and_direct_retention\":"+(code==0?"true":"false")+
        ",\"copy_and_direct_gated_close\":"+(code==0?"true":"false")+
        ",\"bounded_jobs_slots_bytes_versions\":"+(code==0?"true":"false")+
        ",\"minted_physical_fence_identity\":"+(code==0?"true":"false")+
        ",\"poisoned_owner_quarantined\":"+(retained?"true":"false")+
        ",\"viewer_executed\":false,\"viewer_geometry_integrated\":false,\"performance_qualified\":false,"
        "\"scope\":\"Standalone immutable VB/R32-IB COPY owner, exact DEFAULT bytes and indexed offscreen draw; no viewer integration or parity certification\"}\n";
    try{writeNew(output,report);}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
    std::cout<<report;return code;
}
