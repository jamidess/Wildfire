// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_native_impostor_cache.h"
// Authored source geometry and the complete unchanged stock GLSL oracle are
// reused here. No GL-generated atlas image is an input to the native cache.
#pragma push_macro("main")
#undef main
#define main impostorCacheUnusedFoundationMain
#include "firedodo_native_impostor_test.cpp"
#undef main
#pragma pop_macro("main")
#include <chrono>

namespace impostor_cache_test
{
namespace base=impostor_test;
using Image=base::Image;
using Fixture=base::Fixture;
static unsigned cpuChecks=0,cacheRequests=0,colorPairs=0,heldPolls=0,lifetimePairs=0;
static void check(bool condition,const char* label) { ++cpuChecks; require(condition,label); }

// Test-only queue ownership. The cache never waits; a single explicit fence
// event retires diagnostic readbacks and makes one later cache poll decisive.
struct QueueBatch
{
    Com<ID3D12CommandAllocator> allocator;
    Com<ID3D12GraphicsCommandList> commands;
    Com<ID3D12Fence> fence;
    explicit QueueBatch(ID3D12Device* device) {
        require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)))&&
            SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&commands)))&&
            SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"independent cache test command/fence owner");
    }
    static void wait(ID3D12Fence* completion,UINT64 value) {
        HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"cache test fence event");
        const auto hr=completion->SetEventOnCompletion(value,event);
        const auto result=SUCCEEDED(hr)?WaitForSingleObject(event,30000):WAIT_FAILED; CloseHandle(event);
        require(SUCCEEDED(hr)&&result==WAIT_OBJECT_0&&completion->GetCompletedValue()>=value&&
            completion->GetCompletedValue()!=UINT64_MAX,"explicit test queue fence retires without cache busy polling");
    }
    void submit(ID3D12CommandQueue* queue) {
        require(SUCCEEDED(commands->Close()),"cache test commands close"); ID3D12CommandList* lists[]={commands.Get()};
        queue->ExecuteCommandLists(1,lists); require(SUCCEEDED(queue->Signal(fence.Get(),1)),"cache test command retirement ticket");
        wait(fence.Get(),1);
    }
};
static void drain(ID3D12Device* device,ID3D12CommandQueue* queue) {
    Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)))&&
        SUCCEEDED(queue->Signal(fence.Get(),1)),"cache test drain ticket follows actual submitted native producers"); QueueBatch::wait(fence.Get(),1);
}
struct QueueGate
{
    Com<ID3D12Fence> fence; bool released=false;
    QueueGate(ID3D12Device* device,ID3D12CommandQueue* queue) {
        require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)))&&
            SUCCEEDED(queue->Wait(fence.Get(),1)),"test gate holds the actual native queue before producer or consumer submission");
    }
    void release() { require(!released&&SUCCEEDED(fence->Signal(1)),"test gate CPU signal releases pending GPU work"); released=true; }
    ~QueueGate() { if(!released&&fence) (void)fence->Signal(1); }
};
static Fixture material(const base::Pixel& color) {
    auto result=impostor_blend_test::opaque(); result.image=frozen_pbr::texture(27100,{color}); return result;
}
static Image readImage(ID3D12Device* device,ID3D12CommandQueue* queue,const NativeImpostorAtlasImage& image) {
    require(image.valid()&&image.matchesDevice(device)&&image.extent().width==base::side&&image.extent().height==base::side,
        "cache publishes one completed native source image with its real identity and format");
    QueueBatch batch(device); std::array<CloudReadback,3> reads;
    for(unsigned plane=0;plane<3;++plane) {
        auto* texture=image.color(plane); base::transition(batch.commands.Get(),texture,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(reads[plane].create(device,texture,base::side,base::side))&&SUCCEEDED(reads[plane].record(batch.commands.Get(),texture)),
            "cache color readback copies native source texture without GL uploads");
        base::transition(batch.commands.Get(),texture,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    batch.submit(queue); Image result;
    for(unsigned y=0;y<base::side;++y) for(unsigned x=0;x<base::side;++x) for(unsigned plane=0;plane<3;++plane)
        require(SUCCEEDED(reads[plane].copyRgbaPixel(x,y,result.planes[plane][y*base::side+x])),"completed cached native plane is read independently");
    return result;
}
static void compareColors(const Image& actual,const Image& expected,const char* label) {
    unsigned covered=0;
    for(unsigned at=0;at<base::side*base::side;++at) {
        covered+=expected.planes[0][at][3]==1;
        require(actual.planes[0][at][3]==expected.planes[0][at][3],"cached native atlas retains exact source final coverage mask");
        for(unsigned plane=0;plane<3;++plane) for(unsigned channel=0;channel<4;++channel) {
            const float bound=plane<2?.0041f:.00006f;
            const float error=std::fabs(actual.planes[plane][at][channel]-expected.planes[plane][at][channel]);
            if(error>=bound) std::cerr<<label<<" pixel="<<at<<" plane="<<plane<<" channel="<<channel<<" error="<<error<<std::endl;
            require(std::isfinite(actual.planes[plane][at][channel])&&error<bound,"cached native color matches independent stock GL generation at unchanged source-format bounds");
        }
    }
    require(covered>0,"cache color oracle covers actual rendered source pixels"); ++colorPairs;
}

struct HeldBillboard
{
    NativeImpostorBillboardFrame owner;
    std::array<CloudReadback,4> colors;
    CloudReadback depth;
    std::unique_ptr<QueueGate> gate;
    HeldBillboard(ID3D12Device* device,ID3D12CommandQueue* queue,NativeImpostorAtlasImage image) {
        auto input=base::frame({base::billboard(image)}); image={};
        const auto createBegin=base::accepted::info->GetNumStoredMessages();
        require(SUCCEEDED(owner.create(device,queue,base::terminalConfig(),input)),"held consumer owns only a completed cached native atlas lease");
        base::samplerSpans.emplace_back(createBegin,base::accepted::info->GetNumStoredMessages());
        const auto recordBegin=base::accepted::info->GetNumStoredMessages();
        require(SUCCEEDED(owner.record()),"held old-image billboard records before cache replacement or eviction");
        base::clearSpans.emplace_back(recordBegin,base::accepted::info->GetNumStoredMessages());
        for(unsigned plane=0;plane<4;++plane)
            require(SUCCEEDED(colors[plane].create(device,owner.output(plane),base::side,base::side))&&
                SUCCEEDED(colors[plane].record(owner.readbackCommands(),owner.output(plane))),"old cached lease consumer retains its own terminal plane readbacks");
        require(SUCCEEDED(depth.create(device,owner.depthOutput(),base::side,base::side))&&
            SUCCEEDED(depth.record(owner.readbackCommands(),owner.depthOutput())),"old cached lease consumer retains main D32 plane depth");
        input={}; gate=std::make_unique<QueueGate>(device,queue);
        require(SUCCEEDED(owner.submit())&&owner.ready()==E_PENDING,"old lease consumer stays in flight independently of producer queue/cache ownership");
    }
    Image finish() {
        require(owner.ready()==E_PENDING,"cache mutations do not retire the held old-image consumer"); gate->release();
        QueueBatch::wait(owner.completionFence(),owner.completionValue()); require(owner.ready()==S_OK,"held sole lease consumer retires its own authoritative fence");
        Image result;
        for(unsigned y=0;y<base::side;++y) for(unsigned x=0;x<base::side;++x) {
            for(unsigned plane=0;plane<4;++plane)
                require(SUCCEEDED(colors[plane].copyRgbaPixel(x,y,result.planes[plane][y*base::side+x])),"sole old lease remains alive through replaced/evicted cache consumer pixel readback");
            require(SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[y*base::side+x])),"retired old lease consumer depth is independent of cached D24 depth");
        }
        ++lifetimePairs; return result;
    }
};

static HRESULT request(NativeImpostorCache& cache,const ImpostorGenerationSource& input,
    const ImpostorCacheStamp& stamp,const ImpostorCacheStamp* reuse=nullptr,
    ImpostorCacheRequestResult* result=nullptr)
{
    const auto begin=base::accepted::info->GetNumStoredMessages();
    const auto hr=cache.request(input,stamp,reuse,result);
    const auto end=base::accepted::info->GetNumStoredMessages();
    // request owns create+record+submit as one finite transaction. The same
    // precise inherited messages remain scoped to that transaction only.
    base::samplerSpans.emplace_back(begin,end); base::clearSpans.emplace_back(begin,end); ++cacheRequests; return hr;
}
static HRESULT timedPoll(NativeImpostorCache& cache,std::size_t* published=nullptr,std::size_t* discarded=nullptr)
{
    const auto begin=std::chrono::steady_clock::now(); const auto hr=cache.poll(published,discarded);
    const auto elapsed=std::chrono::steady_clock::now()-begin;
    require(elapsed<std::chrono::seconds(1),"cache poll returns promptly while actual GPU fence is held and performs no wait/sleep"); ++heldPolls; return hr;
}
static Image reference(base::Oracle& oracle,const std::vector<Fixture>& fixtures)
{
    base::GlTargets target(oracle,true); return oracle.generate(target,fixtures);
}

static NativeImpostorAtlasImage acquire(NativeImpostorCache& cache,Id avatar,Id resource,const ImpostorCacheStamp& stamp)
{
    NativeImpostorAtlasImage image; require(cache.acquire(avatar,resource,stamp,image)==S_OK&&image.valid(),
        "exact requested avatar/resource/revision stamp acquires a retired native image"); return image;
}
static void complete(ID3D12Device* device,ID3D12CommandQueue* queue,NativeImpostorCache& cache,
    std::size_t expectedPublished,std::size_t expectedDiscarded=0)
{
    drain(device,queue); std::size_t published=99,discarded=99;
    require(timedPoll(cache,&published,&discarded)==S_OK&&published==expectedPublished&&discarded==expectedDiscarded,
        "one nonblocking cache poll publishes only eligible completed producers and reports discarded stale work");
}
static ImpostorCacheBudget budget()
{
    ImpostorCacheBudget result; result.maxEntries=2; result.maxPending=1; result.maxLineages=8; return result;
}
static ImpostorGenerationSource maskBudgetSource(bool masked,bool metadata,bool clipped=false)
{
    constexpr std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    constexpr std::array<float,16> projection{{1,0,0,0,0,1,0,0,0,0,-1,-.25f,0,0,-1,0}};
    auto body=base::flatBody(.5f); body.pose.modelViewProjection=projection;
    body.pose.hasSourceProjectionGLZ=true; body.pose.sourceProjectionGLZ={{0,0,-1,-.5f}};
    body.pose.sourceRasterSubpixelBits=8;
    for(unsigned at=0;at<body.vertices.size();++at)
        body.vertices[at].position={{at%2?.25f:-.25f,at/2?.25f:-.25f,-1.f}};
    if(clipped) body.vertices[0].position[0]=2.f;
    auto result=base::source({body});
    std::array<GrassVertex,3> vertices{};
    const std::array<std::array<float,3>,3> positions{{{{-.2f,-.2f,-.75f}},{{.2f,-.2f,-.75f}},{{0,.2f,-.75f}}}};
    for(unsigned at=0;at<vertices.size();++at) {
        vertices[at].position=positions[at]; vertices[at].normal={{0,0,1}};
        vertices[at].uv={{.25f,.75f}}; vertices[at].color={{255,255,255,255}};
    }
    const std::array<std::uint32_t,3> indices{{0,1,2}};
    GrassDrawSource draw; draw.resource=79101; draw.revision=1;
    draw.vertices=vertices.data(); draw.vertexCount=vertices.size(); draw.indices=indices.data(); draw.indexCount=indices.size();
    draw.texture=&body.image; draw.alphaCutoff=.5f;
    check(result.simpleAttachment.capture(result.avatar.identity(),&draw,1)==GrassCheck::Ready,
        "budget fixture owns a real attachment geometry/material packet without a device");
    GrassDrawMatrices pose; pose.modelView=identity; pose.modelViewProjection=projection;
    pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    result.simpleAttachmentView.width=result.simpleAttachmentView.height=base::side;
    result.simpleAttachmentView.matrices.push_back(pose);
    AvatarDrawState state; state.scope=AvatarDrawScope::ImpostorGeneration; state.minimumAlpha=.5f;
    result.simpleAttachmentStates.push_back(state); result.census.simpleAttachmentDraws=1;
    result.simpleAttachmentAlphaMaskDrawMask=masked?1u:0u; result.census.alphaMaskAttachmentDraws=masked?1u:0u;
    if(metadata) {
        result.depthCamera.enabled=true; result.depthCamera.frame=result.avatar.identity().frame;
        result.depthCamera.extent={base::side,base::side}; result.depthCamera.projection=projection; result.depthCamera.view=identity;
    }
    return result;
}
static void maskOrientationBudget()
{
    for(bool metadata:{false,true}) {
        const auto masked=maskBudgetSource(true,metadata),opaque=maskBudgetSource(false,metadata);
        std::uint64_t maskBytes=99,opaqueBytes=99;
        check(masked.valid()&&opaque.valid()&&selectImpostorAvatarSourceRaster(masked.avatar,masked.view).mode==
            ImpostorAvatarRasterMode::ViewportSnap&&selectImpostorAvatarSourceRaster(opaque.avatar,opaque.view).mode==
            ImpostorAvatarRasterMode::ViewportSnap,"paired mask/opaque budget sources retain the same actual mode1 avatar selection");
        const std::uint64_t bankBytes=std::uint64_t(base::side)*base::side*(metadata?36u:20u);
        check(impostorCacheSourceAtlasBytes(masked,maskBytes)&&maskBytes==2*bankBytes&&
            impostorCacheSourceAtlasBytes(opaque,opaqueBytes)&&opaqueBytes==bankBytes,
            "mask mode1 charges raw and normalized banks while paired old opaque mode1 retains one bank");
        check(fitsImpostorCacheBytes(0,maskBytes,maskBytes)&&!fitsImpostorCacheBytes(0,maskBytes,maskBytes-1)&&
            fitsImpostorCacheBytes(0,opaqueBytes,opaqueBytes)&&!fitsImpostorCacheBytes(0,maskBytes,opaqueBytes),
            "exact mask bank reservation fits, one-byte-short or old opaque-only budget rejects without hiding the extra allocation");
        check(fitsImpostorCacheBytes(maskBytes,maskBytes,2*maskBytes)&&
            !fitsImpostorCacheBytes(maskBytes,maskBytes,2*maskBytes-1),
            "resident and pending mask replacements retain two complete orientation charges at the budget boundary");
        for(unsigned missing=0;missing<2;++missing) {
            auto unsafeMask=masked,unsafeOpaque=opaque;
            for(auto* packet:{&unsafeMask,&unsafeOpaque}) {
                packet->view.matrices[0].sourceRasterSubpixelBits=missing?0u:7u;
                if(missing) { packet->view.matrices[0].hasSourceProjectionGLZ=false; packet->view.matrices[0].sourceProjectionGLZ={}; }
            }
            maskBytes=opaqueBytes=99;
            check(unsafeMask.valid()&&selectImpostorAvatarSourceRaster(unsafeMask.avatar,unsafeMask.view).mode==
                ImpostorAvatarRasterMode::Disabled&&!impostorCacheSourceAtlasBytes(unsafeMask,maskBytes)&&maskBytes==0,
                "unsafe explicit mask raster metadata rejects atomically before atlas budget admission");
            check(unsafeOpaque.valid()&&impostorCacheSourceAtlasBytes(unsafeOpaque,opaqueBytes)&&opaqueBytes==bankBytes,
                "paired legacy opaque missing/unknown metadata still reserves its original single bank");
        }
        for(bool mask:{false,true}) {
            const auto clipped=maskBudgetSource(mask,metadata,true); std::uint64_t clippedBytes=99;
            check(clipped.valid()&&selectImpostorAvatarSourceRaster(clipped.avatar,clipped.view).mode==
                ImpostorAvatarRasterMode::DepthOnlyMirrored&&impostorCacheSourceAtlasBytes(clipped,clippedBytes)&&
                clippedBytes==2*bankBytes,"existing mode3 and new mask mode3 charge the same two banks without an accidental third bank");
        }
    }
}
static void cpu()
{
    const ImpostorCacheStamp original{7,11,13}; check(original.valid()&&original==ImpostorCacheStamp{7,11,13},"exact content/view/lighting revision tokens admit without device or GL creation");
    for(unsigned component=0;component<3;++component) for(Id value:{Id{0},(std::numeric_limits<Id>::max)()}) {
        auto invalid=original; if(component==0) invalid.content=value; else if(component==1) invalid.view=value; else invalid.lighting=value;
        check(!invalid.valid()&&invalid!=original,"each zero/exhausted revision token rejects without hash or fuzzy revision equivalence");
    }
    const auto goodBudget=budget(); check(goodBudget.valid(),"bounded entry/pending/lineage/logical payload budget admits on CPU");
    for(unsigned kind=0;kind<10;++kind) {
        auto invalid=goodBudget;
        if(kind==0) invalid.maxEntries=0; else if(kind==1) invalid.maxPending=0;
        else if(kind==2) invalid.maxPending=invalid.maxEntries+1; else if(kind==3) invalid.maxLineages=invalid.maxEntries-1;
        else if(kind==4) invalid.maxAtlasBytes=0; else if(kind==5) invalid.maxPendingSourceBytes=0;
        else if(kind==6) invalid.maxOwnedSourceBytes=0; else if(kind==7) invalid.maxOwnedSourceBytes=invalid.maxPendingSourceBytes-1;
        else if(kind==8) { invalid.maxEntries=4097; invalid.maxLineages=4097; } else invalid.maxLineages=65537;
        check(!invalid.valid()&&goodBudget.valid(),"zero/contradictory cache bounds reject before any source ownership or GPU calls");
    }
    std::uint64_t atlasBytes=99;
    check(impostorCacheAtlasBytes({16,32},atlasBytes)&&atlasBytes==16ull*32*20,"four source-compatible planes have exact logical 20 bytes per texel accounting");
    for(const Extent invalid:{Extent{0,16},Extent{16,0},Extent{513,16},Extent{16,513}})
        check(!impostorCacheAtlasBytes(invalid,atlasBytes)&&atlasBytes==0,"invalid source cache extents fail atomic logical byte accounting");
    check(impostorCacheAtlasBytes({512,512},atlasBytes)&&atlasBytes==512ull*512*20,"largest admitted source extent has bounded overflow-free logical accounting");
    check(impostorCacheAtlasBytes({16,32},atlasBytes,true)&&atlasBytes==16ull*32*36,
        "optional triangle provenance adds its exact logical 16 bytes per texel");
    check(impostorCacheAtlasBytes({16,32},atlasBytes,false,true)&&atlasBytes==16ull*32*40 &&
        impostorCacheAtlasBytes({512,512},atlasBytes,true,true)&&atlasBytes==512ull*512*72,
        "retained raw plus canonical orientation targets charge every material, D24 and optional geometry plane");
    auto orientedFixture=base::flatBody(.5f);
    for(unsigned at=0;at<orientedFixture.vertices.size();++at)
        orientedFixture.vertices[at].position={{at==0?2.f:.25f,float(at)*.125f,0}};
    orientedFixture.pose.hasSourceProjectionGLZ=true;
    orientedFixture.pose.sourceProjectionGLZ={{0,0,0,0}};
    orientedFixture.pose.sourceRasterSubpixelBits=8;
    const auto oriented=base::source({orientedFixture});
    std::uint64_t privateBytes=0,baselineBytes=0;
    check(oriented.valid()&&selectImpostorAvatarSourceRaster(oriented.avatar,oriented.view).mode==
        ImpostorAvatarRasterMode::DepthOnlyMirrored&&impostorCacheSourceAtlasBytes(oriented,privateBytes)&&
        privateBytes==std::uint64_t(base::side)*base::side*40,
        "actual clipped source selection charges both retained target sets before producer creation");
    for(unsigned mode=0;mode<3;++mode) {
        auto canonical=oriented;
        if(mode==0) canonical.view.matrices[0].sourceRasterSubpixelBits=7;
        else if(mode==1) {
            canonical.view.matrices[0].hasSourceProjectionGLZ=false;
            canonical.view.matrices[0].sourceProjectionGLZ={};
            canonical.view.matrices[0].sourceRasterSubpixelBits=0;
        } else canonical.view.matrices[0].modelViewProjection[0]=.25f;
        check(canonical.valid()&&impostorCacheSourceAtlasBytes(canonical,baselineBytes)&&baselineBytes*2==privateBytes,
            "unknown or absent metadata and unchanged inside-XY mode retain the legacy target charge");
    }
    auto malformed=oriented; malformed.census.complete=false; atlasBytes=99;
    check(!impostorCacheSourceAtlasBytes(malformed,atlasBytes)&&atlasBytes==0,
        "malformed source refuses source-aware reservation atomically before GPU work");
    check(fitsImpostorCacheBytes(0,privateBytes,privateBytes)&&
        !fitsImpostorCacheBytes(0,privateBytes,privateBytes-1)&&
        !fitsImpostorCacheBytes(privateBytes,privateBytes,privateBytes),
        "one exact mirrored reservation fits, one-byte-short and a second held producer reservation refuse");
    check(fitsImpostorCacheBytes(privateBytes,privateBytes,privateBytes*2)&&
        !fitsImpostorCacheBytes(privateBytes,privateBytes,privateBytes*2-1)&&
        !fitsImpostorCacheBytes((std::numeric_limits<std::uint64_t>::max)(),privateBytes,
            (std::numeric_limits<std::uint64_t>::max)()),
        "resident-plus-pending replacement requires both full charges and held uncertain-size arithmetic cannot wrap");
    maskOrientationBudget();
    const auto source=base::source({material({{.19f,.43f,.71f,1}})}); std::uint64_t sourceBytes=0,moreBytes=0;
    check(source.valid()&&impostorCacheSourceBytes(source,sourceBytes)&&sourceBytes>sizeof(source),"deep owned geometry/state/image/matrix payload is charged independently of rendered GL pixels");
    auto more=source; more.view.matrices.push_back(more.view.matrices[0]);
    check(impostorCacheSourceBytes(more,moreBytes)&&moreBytes==sourceBytes+2*sizeof(AvatarDrawMatrices),"owned source accounting charges deep matrix payload twice for source and renderer copies");
    more=source; more.avatarPost[0].view.matrices.push_back(GrassDrawMatrices{});
    check(impostorCacheSourceBytes(more,moreBytes)&&moreBytes==sourceBytes+2*sizeof(GrassDrawMatrices),"copied optional post payload is charged even when not executed");
    impostor_cache_detail::SourceByteCounter counter;
    check(counter.add((std::numeric_limits<std::uint64_t>::max)())&&!counter.add(1)&&counter.value==(std::numeric_limits<std::uint64_t>::max)(),"source-byte addition overflows refuse without wraparound");
    counter={}; check(!counter.add((std::numeric_limits<std::uint64_t>::max)(),2)&&counter.value==0,"source-byte stride multiplication overflows refuse atomically");
    ImpostorCacheLineage lineage;
    check(!lineage.initialize(0,1702,1703,original)&&!lineage.initialize(1701,0,1703,original)&&
        !lineage.initialize(1701,1702,0,original)&&lineage.avatar()==0,"malformed identity tokens leave fresh CPU lineage uninitialized");
    check(lineage.initialize(1701,1702,1703,original)&&lineage.dirtySerial()==1&&lineage.generation()==0,"first resource incarnation establishes independent desired stamp and serial");
    const ImpostorIdentity first{1701,1702,1,1703}; const auto firstSerial=lineage.dirtySerial();
    check(!lineage.initialize(1701,1702,1703,original)&&lineage.accepts(first,original)&&lineage.acceptSubmitted(first,original)&&
        lineage.publishable(first,original,firstSerial),"lineage admits one submitted generation and preserves its precise publication ticket");
    check(!lineage.accepts(first,original)&&!lineage.acceptSubmitted(first,original)&&lineage.generation()==1,"duplicate/stale submission cannot reset generation policy");
    for(unsigned field=0;field<4;++field) {
        auto wrong=first; if(field==0) ++wrong.avatar; else if(field==1) ++wrong.resource; else if(field==2) wrong.generation=0; else ++wrong.backend;
        check(!lineage.accepts(wrong,original)&&!lineage.publishable(wrong,original,firstSerial),"avatar/resource/generation/backend mismatch cannot alias a native lineage");
    }
    for(unsigned component=0;component<3;++component) {
        auto changed=original; if(component==0) ++changed.content; else if(component==1) ++changed.view; else ++changed.lighting;
        auto next=first; next.generation=lineage.generation()+1;
        check(!lineage.accepts(next,changed)&&lineage.invalidate(1702,changed)&&!lineage.publishable(first,original,firstSerial)&&
            lineage.acceptSubmitted(next,changed)&&lineage.publishable(next,changed,lineage.dirtySerial()),"each actual revision invalidates prior publication and admits only matching newer source");
        check(lineage.invalidate(1702,original),"desired revision can be changed back only with another independent dirty serial");
        // Every accepted generation remains monotonic even if exact stamps repeat.
        if(component!=2) {
            ImpostorIdentity latest{1701,1702,lineage.generation()+1,1703};
            check(lineage.acceptSubmitted(latest,original),"matching repeated stamp still uses a strictly newer generation");
        }
    }
    const auto beforeResource=lineage.generation(); const auto beforeSerial=lineage.dirtySerial();
    check(!lineage.invalidate(1701,original)&&lineage.resource()==1702&&lineage.dirtySerial()==beforeSerial,"old resource incarnation refuses without advancing desired serial");
    check(lineage.invalidate(1704,original)&&lineage.resource()==1704&&lineage.generation()==beforeResource,"resource reallocation advances storage lineage without resetting source generation");
    ImpostorIdentity nextResource{1701,1704,beforeResource+1,1703};
    check(lineage.acceptSubmitted(nextResource,original)&&!lineage.accepts(first,original),"new storage requires globally newer generation and cannot revive old incarnation");
    const auto sameStampSerial=lineage.dirtySerial(); check(lineage.invalidate(1704,original)&&
        !lineage.publishable(nextResource,original,sameStampSerial),"repeated dirty event with identical revisions still rejects a late pending completion");
    NativeImpostorCache empty; NativeImpostorAtlasImage image;
    check(empty.create(nullptr,nullptr,1703,goodBudget)==E_INVALIDARG&&empty.acquire(1701,1702,original,image)==E_UNEXPECTED&&!image.valid(),"CPU invalid cache create and uncreated lookup leave no speculative device/image");
    std::cout<<"[PASS] Native impostor cache CPU="<<cpuChecks<<" devices=0 GLContexts=0 exactNativeTokens=1 UUIDRegistryClaim=0"<<std::endl;
}
static void lifecycle(base::Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* producerQueue,ID3D12CommandQueue* consumerQueue)
{
    const std::vector<Fixture> first{material({{.19f,.43f,.71f,1}})},second{material({{.83f,.27f,.11f,1}})};
    const auto firstExpected=reference(oracle,first),secondExpected=reference(oracle,second);
    const ImpostorCacheStamp initial{1,1,1},viewChanged{1,2,1},contentChanged{2,2,1};
    auto cacheOwner=std::make_unique<NativeImpostorCache>(); auto& cache=*cacheOwner;
    require(cache.create(device,producerQueue,1703,budget())==S_OK&&cache.backend()==1703&&cache.matchesDevice(device)&&
        cache.matchesQueue(producerQueue)&&!cache.matchesQueue(consumerQueue),"bounded native cache binds exact device/queue/backend once");
    require(cache.create(device,producerQueue,1703,budget())==E_UNEXPECTED,"native cache cannot silently reset an existing backend owner");
    require(cache.invalidate(1701,1702,initial)==S_OK,"native dirty state is independent of source GL cache publication");
    QueueGate heldProducer(device,producerQueue); auto input=base::source(first); ImpostorCacheRequestResult submitted;
    require(request(cache,input,initial,nullptr,&submitted)==S_OK&&submitted.disposition==ImpostorCacheRequestDisposition::Submitted,
        "authored complete native source enters a real producer instead of importing a rendered GL atlas"); input={};
    std::size_t published=99,discarded=99; require(timedPoll(cache,&published,&discarded)==E_PENDING&&published==0&&discarded==0,
        "held native producer cannot publish speculative cache pixels");
    NativeImpostorAtlasImage image; require(cache.acquire(1701,1702,initial,image)==S_FALSE&&!image.valid(),"unretired generation is unavailable to main billboard lookup");
    auto duplicate=base::source(first,2); require(request(cache,duplicate,initial)==E_PENDING,"same avatar pending producer cannot be replaced in flight");
    auto unrelated=base::source(second); unrelated.identity.avatar=1801; unrelated.identity.resource=1802;
    const auto pending=cache.stats(); const auto messageCount=base::accepted::info->GetNumStoredMessages();
    require(request(cache,unrelated,initial)==E_OUTOFMEMORY&&cache.stats().pendingProducers==1&&cache.stats().atlasBytes==pending.atlasBytes&&
        base::accepted::info->GetNumStoredMessages()==messageCount,"pending producer budget rejects another avatar without evicting or rebuilding in-flight work");
    require(request(cache,duplicate,viewChanged)==E_PENDING&&cache.acquire(1701,1702,initial,image)==S_FALSE&&!image.valid(),
        "new desired revision request reports busy while revoking pending obsolete publication");
    require(cache.invalidate(1701,1702,viewChanged)==S_OK&&cache.acquire(1701,1702,viewChanged,image)==S_FALSE&&!image.valid(),
        "explicit repeated invalidation dirties even an equal desired revision before its pending fence retires");
    heldProducer.release(); complete(device,producerQueue,cache,0,1);
    require(cache.stats().pendingProducers==0&&cache.stats().residentImages==0&&cache.stats().discarded==1,
        "late completion cannot revive an invalidated native cache");
    require(request(cache,base::source(first,2),viewChanged)==S_OK,"newer source generation retries after stale completion retires"); complete(device,producerQueue,cache,1);
    image=acquire(cache,1701,1702,viewChanged); require(image.identity().generation==2&&image.identity().backend==1703,
        "published native image identifies exact accepted backend and replacement generation");
    compareColors(readImage(device,producerQueue,image),firstExpected,"completed requested generation");
    const auto oneAtlasBytes=cache.stats().atlasBytes; auto* firstTexture=image.color(0);
    for(unsigned repeat=0;repeat<4;++repeat) { auto reused=acquire(cache,1701,1702,viewChanged);
        require(reused.color(0)==firstTexture&&reused.identity().generation==2&&cache.stats().pendingProducers==0,
            "repeated exact cache lookup reuses immutable native resources without issuing another producer"); }
    for(unsigned kind=0;kind<3;++kind) {
        auto invalid=base::source(first,3); if(kind==0) ++invalid.identity.backend;
        else if(kind==1) { invalid.identity.avatar=1801; invalid.identity.resource=1702; }
        else invalid.census.attachmentDraws=1;
        const auto before=cache.stats(); const auto messages=base::accepted::info->GetNumStoredMessages(); ImpostorCacheRequestResult result;
        require(request(cache,invalid,viewChanged,nullptr,&result)==E_INVALIDARG&&result.disposition==ImpostorCacheRequestDisposition::None&&
            cache.stats().published==before.published&&cache.stats().ownedSourceBytes==before.ownedSourceBytes&&
            base::accepted::info->GetNumStoredMessages()==messages,"backend/resource alias/incomplete source rejects atomically before cache dirtying, eviction or native GPU work");
        auto preserved=acquire(cache,1701,1702,viewChanged); require(preserved.color(0)==firstTexture,"invalid request preserves independent valid cache lookup");
    }
    auto output=image; require(cache.acquire(1701,1702,initial,output)==S_FALSE&&!output.valid()&&
        cache.acquire(1701,1802,viewChanged,output)==S_FALSE&&!output.valid(),"revision and resource mismatch clear caller's previously valid native image output");
    require(request(cache,base::source(first,2),viewChanged)==E_INVALIDARG,"already admitted generation cannot replay after publication");
    QueueGate compatibleProducer(device,producerQueue); ImpostorCacheRequestResult compatible;
    require(request(cache,base::source(first,3),viewChanged,&viewChanged,&compatible)==S_OK&&
        compatible.disposition==ImpostorCacheRequestDisposition::SubmittedWithCompatibleImage,
        "same content/view/lighting requires explicit exact compatibility authorization to reuse an old completed image during replacement");
    auto compatibleImage=acquire(cache,1701,1702,viewChanged);
    require(compatibleImage.color(0)==firstTexture&&compatibleImage.identity().generation==2&&timedPoll(cache)==E_PENDING,
        "explicit compatible pending replacement exposes only the prior retired image");
    compatibleProducer.release(); complete(device,producerQueue,cache,1);
    auto oldImage=acquire(cache,1701,1702,viewChanged); require(oldImage.identity().generation==3&&oldImage.color(0)!=firstTexture,
        "completed same-stamp replacement atomically publishes its separately generated native resources"); compatibleImage={}; image={};
    base::GlTargets glCache(oracle,true),glTerminal(oracle,false); (void)oracle.generate(glCache,first);
    glTerminal.bind(); oracle.terminalDraw(base::billboard(oldImage),glCache); const auto oldTerminal=glTerminal.read();
    HeldBillboard heldConsumer(device,consumerQueue,oldImage); oldImage={};
    require(cache.invalidate(1701,1702,contentChanged)==S_OK,"new source content invalidates main lookup before native regeneration");
    const auto beforeBad=cache.stats(); const auto beforeBadMessages=base::accepted::info->GetNumStoredMessages();
    require(request(cache,base::source(second,4),contentChanged,&viewChanged)==E_INVALIDARG&&
        cache.stats().pendingProducers==beforeBad.pendingProducers&&base::accepted::info->GetNumStoredMessages()==beforeBadMessages,
        "old revision reuse authorization refuses atomically before native GPU allocation");
    require(cache.acquire(1701,1702,contentChanged,image)==S_FALSE&&!image.valid(),"changed content cannot implicitly sample the last retired cache");
    require(request(cache,base::source(second,4),contentChanged)==S_OK,"content replacement renders new authored native color"); complete(device,producerQueue,cache,1);
    image=acquire(cache,1701,1702,contentChanged); compareColors(readImage(device,producerQueue,image),secondExpected,"replacement source color");
    require(impostor_blend_test::differences(firstExpected,secondExpected)>0,"replacement oracle colors materially differ beyond inherited bounds");
    require(heldConsumer.owner.ready()==E_PENDING,"publishing replacement on producer queue cannot release old sole consumer lease"); image={};

    // Fill two resident slots, refresh A, and prove C is the retired LRU victim.
    auto third=base::source(first); third.identity.avatar=1901; third.identity.resource=1902;
    require(cache.invalidate(1901,1902,initial)==S_OK&&request(cache,third,initial)==S_OK,"second avatar receives an independent native cache lineage"); complete(device,producerQueue,cache,1);
    image=acquire(cache,1701,1702,contentChanged); image={};
    require(cache.invalidate(1801,1802,initial)==S_OK&&request(cache,unrelated,initial)==S_OK,"bounded residency admits another source by evicting a completed LRU image"); complete(device,producerQueue,cache,1);
    require(cache.acquire(1901,1902,initial,image)==S_FALSE&&!image.valid()&&cache.stats().residentImages==2&&cache.stats().evicted>=1,
        "LRU eviction releases only cache residency and clears missing lookup output");
    image=acquire(cache,1701,1702,contentChanged); image={};
    require(request(cache,third,initial)==E_INVALIDARG,"retired LRU eviction retains monotonic generation tombstone");
    third.identity.generation=2; require(request(cache,third,initial)==S_OK,"higher generation can replace an evicted lineage without reviving stale generation"); complete(device,producerQueue,cache,1);
    auto resized=base::source(second,5,base::side/2,base::side); resized.identity.resource=1704;
    require(cache.invalidate(1701,1704,contentChanged)==S_OK&&request(cache,resized,contentChanged)==S_OK,"source storage resize advances native resource incarnation independently of authored image/GL names"); complete(device,producerQueue,cache,1);
    image=acquire(cache,1701,1704,contentChanged);
    require(image.identity().generation==5&&image.extent().width==base::side/2&&image.extent().height==base::side&&
        image.color(0)->GetDesc().Width==base::side/2&&image.color(2)->GetDesc().Height==base::side,
        "new resource incarnation publishes actual resized native planes with globally newer generation"); image={};
    require(cache.acquire(1701,1702,contentChanged,image)==S_FALSE&&!image.valid()&&
        cache.invalidate(1701,1702,contentChanged)==E_INVALIDARG&&request(cache,base::source(second,6),contentChanged)==E_INVALIDARG,
        "old storage lineage cannot revive or acquire after native resize even with a newer content generation");
    require(cache.close()==S_OK&&cache.stats().closed&&cache.stats().residentImages==0&&cache.stats().pendingProducers==0,
        "completed cache close revokes all lookup residency without waiting on the independently held consumer");
    require(cache.acquire(1701,1702,contentChanged,image)==E_UNEXPECTED&&!image.valid(),"closed backend cache clears caller output and cannot publish another lease");
    cacheOwner.reset();
    base::compareTerminal(heldConsumer.finish(),oldTerminal,"sole old image lease survives replacement, LRU eviction and cache destruction through consumer fence");

    std::uint64_t sourceBytes=0; require(impostorCacheSourceBytes(base::source(first),sourceBytes)&&sourceBytes>0&&oneAtlasBytes>0,"source and logical atlas accounting are positive finite bounds");
    for(unsigned kind=0;kind<2;++kind) {
        auto limited=budget(); if(kind==0) limited.maxAtlasBytes=oneAtlasBytes-1;
        else limited.maxPendingSourceBytes=sourceBytes-1;
        NativeImpostorCache limitedCacheOwner; require(limitedCacheOwner.create(device,producerQueue,1703,limited)==S_OK&&limitedCacheOwner.invalidate(1701,1702,initial)==S_OK,"tiny valid budget creates without speculative producer");
        const auto start=base::accepted::info->GetNumStoredMessages(); require(request(limitedCacheOwner,base::source(first),initial)==E_OUTOFMEMORY&&
            limitedCacheOwner.stats().pendingProducers==0&&limitedCacheOwner.stats().atlasBytes==0&&limitedCacheOwner.stats().ownedSourceBytes==0&&base::accepted::info->GetNumStoredMessages()==start,
            "atlas/pending-source budget rejects before native create or any debug-producing GPU calls"); require(limitedCacheOwner.close()==S_OK,"budget rejection leaves safely closable cache");
    }
    auto ownedBudget=budget(); ownedBudget.maxPendingSourceBytes=ownedBudget.maxOwnedSourceBytes=sourceBytes;
    NativeImpostorCache owned; require(owned.create(device,producerQueue,1703,ownedBudget)==S_OK&&request(owned,base::source(first),initial)==S_OK,
        "logical total-source budget admits exactly one source reservation"); complete(device,producerQueue,owned,1);
    auto externalOld=acquire(owned,1701,1702,initial); QueueGate ownedGate(device,producerQueue);
    require(request(owned,unrelated,initial)==S_OK&&owned.stats().pendingProducers==1&&owned.stats().residentImages==0&&
        owned.stats().evicted==1&&owned.stats().ownedSourceBytes==sourceBytes&&externalOld.valid(),
        "total owned source pressure evicts completed residency while copied old lease stays alive outside explicit cache budget");
    ownedGate.release(); complete(device,producerQueue,owned,1);
    compareColors(readImage(device,producerQueue,externalOld),firstExpected,"copied native image survives logical source-budget eviction"); externalOld={}; require(owned.close()==S_OK,"source-budget cache closes after real producer retirement");
    auto pendingBudget=budget(); pendingBudget.maxPending=2; pendingBudget.maxAtlasBytes=oneAtlasBytes;
    NativeImpostorCache closing; require(closing.create(device,producerQueue,1703,pendingBudget)==S_OK,"one-atlas pending budget cache creates");
    require(closing.invalidate(1701,1702,initial)==S_OK,"pending close fixture owns one independent desired lineage"); QueueGate closingGate(device,producerQueue);
    require(request(closing,base::source(first),initial)==S_OK,"pending-close producer submits actual source work"); const auto heldBytes=closing.stats();
    require(request(closing,unrelated,initial)==E_OUTOFMEMORY&&closing.stats().pendingProducers==1&&closing.stats().atlasBytes==heldBytes.atlasBytes&&
        closing.stats().ownedSourceBytes==heldBytes.ownedSourceBytes,"atlas byte pressure cannot evict an in-flight producer even when pending-count budget permits two");
    const auto closeBegin=std::chrono::steady_clock::now(); require(closing.close()==E_PENDING&&std::chrono::steady_clock::now()-closeBegin<std::chrono::seconds(1),
        "close never blocks for held GPU work");
    require(closing.stats().closed&&closing.stats().pendingProducers==1&&closing.stats().ownedSourceBytes==heldBytes.ownedSourceBytes&&
        closing.acquire(1701,1702,initial,image)==E_UNEXPECTED&&!image.valid()&&request(closing,base::source(first,2),initial)==E_UNEXPECTED,
        "pending close revokes consumers/requests while retaining producer command/resources/source ownership");
    require(timedPoll(closing)==E_PENDING,"closed cache remains nonblocking and retains actual pending retirement");
    closingGate.release(); complete(device,producerQueue,closing,0,1);
    require(closing.close()==S_OK&&closing.stats().pendingProducers==0&&closing.stats().ownedSourceBytes==0&&closing.stats().atlasBytes==0,
        "closed pending producer is discarded only after its fence retires and cache may then be destroyed safely");
    auto lineageBudget=budget(); lineageBudget.maxLineages=2; NativeImpostorCache tombstones;
    require(tombstones.create(device,producerQueue,1703,lineageBudget)==S_OK&&tombstones.invalidate(1701,1702,initial)==S_OK&&
        tombstones.invalidate(1801,1802,initial)==S_OK,"configured incarnation tombstone cap admits exactly two resource owners");
    require(tombstones.invalidate(1901,1902,initial)==E_OUTOFMEMORY&&tombstones.invalidate(1701,1704,initial)==E_OUTOFMEMORY&&
        tombstones.invalidate(1901,1702,initial)==E_INVALIDARG&&tombstones.stats().lineages==2&&tombstones.stats().pendingProducers==0,
        "exhausted incarnation budget and cross-avatar resource alias refuse without recycling tombstones or speculative GPU work");
    require(tombstones.close()==S_OK,"metadata-only tombstone cache closes without creating GPU producers");
}

} // namespace impostor_cache_test

int main(int argc,char** argv)
{
    using namespace impostor_cache_test; cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"isolated cache suite accepts CPU-only flag only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"cache actual D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"cache hardware DXGI factory");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"cache hardware adapter metadata");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"cache lifecycle uses actual hardware native resources"); Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"cache unfiltered bounded native diagnostic queue");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Com<ID3D12CommandQueue> producerQueue,consumerQueue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&producerQueue)))&&
        SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&consumerQueue))),"independent producer and held main consumer direct queues");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=producerQueue.Get();
    spatial_alpha_test::gl_oracle::Context context; base::Oracle oracle;
    lifecycle(oracle,device.Get(),producerQueue.Get(),consumerQueue.Get()); base::validateDebug();
    std::cout<<"[PASS] Native impostor CACHE CPU="<<cpuChecks<<" sourceRequests="<<cacheRequests<<" independentColorPairs="<<colorPairs
        <<" boundedNonblockingPolls="<<heldPolls<<" soleConsumerLeasePairs="<<lifetimePairs
        <<" originalMaterialBounds=.0041/.00006 GLAtlasUploadsToNative=0 exactNativeTokens=1 UUIDRegistryClaim=0"
        <<" totalVRAMBudgetClaim=0 viewerCollectorClaim=0 completeAvatarCoverageClaim=0"<<std::endl;
    return 0;
}
