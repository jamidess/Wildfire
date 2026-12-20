// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Targeted native source ownership proof. The optional raster-provenance MRT
// must follow the actual D24 winner, independently of canonical material masks.
// This suite observes native resources only; it creates no GL context or image.
#pragma push_macro("main")
#undef main
#define main geometryOwnerUnusedAttachmentMain
#include "firedodo_native_impostor_simple_attachment_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_impostor_cache_policy.h"

namespace impostor_geometry_owner_test {
namespace attachment=impostor_simple_attachment_test;
namespace base=impostor_test;
namespace post=impostor_post_test;
using Pixel=base::Pixel;
constexpr unsigned side=base::side;
static unsigned cpuChecks=0,cases=0,attachmentPixels=0,invalidatedPixels=0;
static unsigned preservedPixels=0,postCases=0,heldProducer=0,heldConsumer=0,nullCases=0,cacheBudgetWitness=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
struct GateRelease {
    ID3D12Fence* fence=nullptr;
    ~GateRelease() { if(fence) fence->Signal(1); }
};

static attachment::Face prim() {
    attachment::Face result;
    result.pose.modelView=attachment::identity(); result.pose.modelViewProjection=attachment::projection();
    result.pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    result.textureMatrix=attachment::identity(); result.state.cullEnabled=false;
    result.image=frozen_pbr::texture(79901,{{.43f,.61f,.29f,1}});
    const std::array<std::array<float,2>,4> corners{{{{-.8f,-.8f}},{{.8f,-.8f}},{{-.8f,.8f}},{{.8f,.8f}}}};
    for(unsigned at=0;at<4;++at) {
        result.vertices[at].position={{corners[at][0],corners[at][1],-1}};
        result.vertices[at].normal={{0,0,1}}; result.vertices[at].color={{255,255,255,0}};
    }
    return result;
}
static base::Fixture deferred(unsigned kind,float distance,bool masked=false,bool clipped=false) {
    auto result=attachment::rectangle(-.3f,.3f,-.3f,.3f,distance,{{.71f,.23f,.47f,clipped?.1f:1.f}});
    result.state.scope=AvatarDrawScope::ImpostorGeneration; result.state.minimumAlpha=.5f;
    result.state.depthTest=result.state.depthWrite=true; result.state.depthFunction=0x0203; result.state.cullEnabled=false;
    if(kind==1) { result.pose.body=false; result.pose.cloth=false; result.clothDefine=-1; }
    if(kind==2) {
        result.state.transparentBody=true; result.state.blendEnabled=true;
        auto& blend=result.state.blends[0]; blend.enabled=true;
        blend.sourceRgb=blend.sourceAlpha=0x0302; blend.destinationRgb=blend.destinationAlpha=0x0303;
    }
    if(masked) result.state.colorWriteMasks={{0,0,0,0}};
    return result;
}
static base::Fixture background() {
    return attachment::rectangle(-.95f,.95f,-.95f,.95f,2.5f,{{.19f,.37f,.73f,1}});
}
static std::vector<base::Fixture> deferredCase(unsigned kind,float distance,bool masked) {
    // The actual source orders rigid eyes before the opaque body. Both still
    // follow the attachment prefix, so each can independently win its D24.
    auto winner=deferred(kind,distance,masked);
    return kind==1?std::vector<base::Fixture>{winner,background()}:
        std::vector<base::Fixture>{background(),winner};
}
static post::Eye eye(float distance,bool writes=true,bool tests=true,bool clipped=false) {
    post::Eye result(0.f);
    result.pose.modelViewProjection=attachment::projection(); result.pose.modelView=attachment::identity();
    result.pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    result.animation=attachment::identity();
    for(unsigned joint=0;joint<15;++joint) {
        result.state.avatarSkin.palette[joint]={{1,0,0,0}};
        result.state.avatarSkin.palette[joint+15]={{0,1,0,0}};
        result.state.avatarSkin.palette[joint+30]={{0,0,1,0}};
    }
    result.state.depthTest=tests; result.state.depthWrite=writes;
    result.state.colorWriteMask=0; result.state.blendEnabled=true;
    result.state.minimumAlpha=.5f; result.state.nearClip=.125f;
    result.state.cullMode=AlphaBlendCullMode::None;
    result.image=frozen_pbr::texture(79902,{{.77f,.32f,.11f,clipped?.1f:1.f}});
    const std::array<std::array<float,2>,4> corners{{{{-.3f,-.3f}},{{.3f,-.3f}},{{-.3f,.3f}},{{.3f,.3f}}}};
    for(unsigned at=0;at<4;++at) {
        result.vertices[at].position={{corners[at][0]*distance,corners[at][1]*distance,-distance}};
        result.vertices[at].normal={{0,0,1}}; result.vertices[at].weights={{0,0,0,0}};
    }
    return result;
}
static ImpostorGenerationSource generation(const std::vector<base::Fixture>& material,
    const post::Eyes* eyes=nullptr,bool withAttachment=true,bool withDepth=true) {
    auto packet=eyes?post::generation(material,*eyes,true):base::source(material);
    packet.depthCamera=attachment::camera();
    if(!withDepth) packet.depthCamera={};
    if(withAttachment) attachment::attach(packet,{prim()});
    require(packet.valid(),"targeted source preserves the actual whole-avatar/attachment/camera admission contract");
    return packet;
}
static void cpu() {
    const auto baseline=generation({background()});
    check(baseline.valid()&&baseline.simpleAttachment.draws().size()==1&&baseline.depthCamera.enabled,
        "one actual source attachment and a required opaque body own one finite perspective generation");
    for(unsigned kind=0;kind<3;++kind) for(float distance:{.75f,1.f,1.25f}) for(bool masked:{false,true}) {
        const auto packet=generation(deferredCase(kind,distance,masked));
        check(packet.valid(),"opaque/rigid/transparent front/equal/behind D24 winners preserve canonical mask/blend variants");
    }
    auto noWrite=deferred(0,.75f); noWrite.state.depthWrite=false;
    auto invalid=base::source({background(),noWrite}); invalid.depthCamera=attachment::camera(); attachment::attach(invalid,{prim()});
    check(!invalid.valid(),"ordinary deferred depth-write-off remains outside the whole-source contract instead of broadening production admission");
    for(unsigned invocation=0;invocation<2;++invocation) for(float distance:{.75f,1.f}) {
        post::Eyes eyes; eyes[0]={eye(2.f)}; eyes[1]={eye(2.f)}; eyes[invocation]={eye(distance)};
        check(generation({background()},&eyes).valid(),"both physical source eye invocation slots admit independent front and equal-depth ownership");
    }
    for(unsigned mode=0;mode<3;++mode) {
        post::Eyes eyes; for(auto& invocation:eyes) invocation={eye(.75f,mode!=0,mode!=1,mode==2)};
        check(generation({background()},&eyes).valid(),"legal post-eye write-off/test-off/alpha-reject controls retain complete source packets");
    }
    check(generation({background()},nullptr,false).valid()&&generation({background()},nullptr,true,false).valid(),
        "no-attachment and disabled-depth source compatibility remain separately admitted");
    std::uint64_t original=0,extended=0;
    check(impostorCacheAtlasBytes({512,512},original)&&impostorCacheAtlasBytes({512,512},extended,true)&&
        original==512ull*512*20&&extended==512ull*512*36&&extended-original==512ull*512*16,
        "RGBA32F metadata adds exactly sixteen bounded logical bytes per texel beyond the established twenty");
    for(const auto dimensions:std::array<Extent,3>{{{0,16},{513,16},{16,513}}}) {
        extended=17; check(!impostorCacheAtlasBytes(dimensions,extended,true)&&extended==0,
            "invalid optional atlas dimensions reject atomically before reservation");
    }
    GrassDraw draw; draw.firstIndex=0; draw.indexCount=6; std::uint32_t first=0;
    check(impostorGeometryMetadataTriangleBase(draw,first)&&first==1&&
        impostorGeometryMetadataFormat==DXGI_FORMAT_R32G32B32A32_FLOAT,
        "geometry metadata begins at a nonzero exact float triangle ID and uses the declared four-float format");
    draw.firstIndex=1; check(!impostorGeometryMetadataTriangleBase(draw,first)&&first==0,"unaligned triangle identities fail before source commands");
    draw.firstIndex=(impostorGeometryMetadataMaxTriangle-1)*3; draw.indexCount=3;
    check(impostorGeometryMetadataTriangleBase(draw,first)&&first==impostorGeometryMetadataMaxTriangle&&
        float(first)==16777216.f,"the last exact float triangle identity remains usable");
    draw.indexCount=6;
    check(!impostorGeometryMetadataTriangleBase(draw,first)&&first==0,"triangle ID overflow cannot silently alias another source triangle");
    ImpostorGeometryMetadataTarget fresh;
    check(!fresh.resource()&&fresh.rtv().ptr==0,"fresh metadata owner exposes no speculative allocation or descriptor");
    std::cout<<"[PASS] Geometry owner CPU="<<cpuChecks<<" devices=0 GLContexts=0"<<std::endl;
}

static NativeImpostorAtlasImage produce(ID3D12Device* device,ID3D12CommandQueue* queue,
    ImpostorGenerationSource packet,bool hold=false) {
    NativeImpostorAtlas owner; std::string diagnostic;
    const auto start=base::accepted::info->GetNumStoredMessages();
    const auto created=owner.create(device,queue,packet,&diagnostic);
    if(FAILED(created)) std::cerr<<diagnostic<<std::endl;
    require(SUCCEEDED(created),"targeted actual native source allocates only after complete ownership admission");
    base::samplerSpans.emplace_back(start,base::accepted::info->GetNumStoredMessages());
    const auto clear=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(owner.record()),"targeted source records attachment prefix, real body/rigid/alpha and optional physical eyes");
    base::clearSpans.emplace_back(clear,base::accepted::info->GetNumStoredMessages());
    Microsoft::WRL::ComPtr<ID3D12Fence> gate;
    if(hold) require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1)),
        "authoritative source queue holds actual metadata and D24 completion");
    const GateRelease release{gate.Get()};
    packet={}; require(SUCCEEDED(owner.submit()),"caller source arrays expire before producer completion");
    if(hold) {
        require(owner.ready()==E_PENDING&&!owner.image().valid()&&!owner.image().geometry(),
            "pending producer cannot publish even its optional metadata plane");
        require(SUCCEEDED(gate->Signal(1)),"source producer gate releases without a viewer or GL producer"); ++heldProducer;
    }
    require(SUCCEEDED(owner.wait(30000)),"actual source authoritative fence retires before image publication");
    auto image=owner.image(); require(image.valid()&&image.matchesDevice(device)&&image.completionFence()&&
        image.completionFence()->GetCompletedValue()>=image.completionValue(),"published native metadata shares the exact source lease and retired completion ticket");
    return image; // The producer owner is destroyed; only this immutable lease survives.
}
struct Observed { std::array<Pixel,side*side> metadata{}; std::array<float,side*side> depth{}; };
static Observed observe(ID3D12Device* device,ID3D12CommandQueue* queue,NativeImpostorAtlasImage image,bool hold=false) {
    auto* const metadata=image.geometry(); auto* const depth=image.depth();
    require(metadata&&depth&&metadata!=depth,"actual retired source lease owns distinct metadata and D24 allocations");
    const auto description=metadata->GetDesc();
    require(description.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D&&description.Format==impostorGeometryMetadataFormat&&
        description.Width==side&&description.Height==side&&description.DepthOrArraySize==1&&description.MipLevels==1&&description.SampleDesc.Count==1,
        "actual optional resource has the promised RGBA32F format, extent, mip and sample count");
    CloudCommandContext commands; CloudReadback metaRead; base::Depth24Readback depthRead;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"source metadata observation owns its independent native consumer list");
    for(auto* resource:{metadata,depth}) base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(metaRead.create(device,metadata,side,side))&&SUCCEEDED(metaRead.record(commands.list(),metadata)),"actual source RGBA32F copied only to diagnostic readback");
    depthRead.record(device,commands.list(),depth);
    for(auto* resource:{metadata,depth}) base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    Microsoft::WRL::ComPtr<ID3D12Fence> gate;
    if(hold) require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1)),
        "actual metadata consumer queue is held after producer destruction");
    const GateRelease release{gate.Get()};
    auto retained=image; image={}; require(SUCCEEDED(commands.submit()),"only copied immutable lease retains source resources during observation");
    if(hold) {
        require(commands.ready()==E_PENDING&&retained.valid()&&retained.geometry()==metadata&&retained.depth()==depth,
            "source image lease survives actual pending consumer without reallocating provenance");
        require(SUCCEEDED(gate->Signal(1)),"consumer gate releases while source image lease remains owned"); ++heldConsumer;
    }
    require(SUCCEEDED(commands.wait(30000)),"metadata and D24 observation retires before lease release");
    Observed result; result.depth=depthRead.read();
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x)
        require(SUCCEEDED(metaRead.copyRgbaPixel(x,y,result.metadata[y*side+x])),"actual retired RGBA32F metadata observed without converted GL images");
    require(retained.geometry()==metadata&&retained.depth()==depth,"readback restores immutable source resources to their published read states");
    retained={}; return result;
}
static float distanceDepth(float distance) {
    const auto p=attachment::projection(); return (-p[10]*distance+p[11])/distance;
}
static void verify(const Observed& image,bool invalidated,float winningDistance,const char* label) {
    unsigned inner=0,outer=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const double nx=(x+.5)*2/side-1,ny=1-(y+.5)*2/side;
        const double radius=(std::max)(std::abs(nx),std::abs(ny)); const auto at=y*side+x;
        if(radius>=.65) continue;
        const bool inside=radius<.22; if(!inside&&radius<.4) continue;
        const auto& value=image.metadata[at];
        if(inside&&invalidated) {
            if(value!=Pixel{{0,0,0,0}}) std::cerr<<label<<" stale metadata at "<<x<<","<<y<<" = "<<value[0]<<","<<value[1]<<","<<value[2]<<","<<value[3]<<std::endl;
            require(value==Pixel{{0,0,0,0}},"later actual D24 winner clears attachment provenance even when canonical material masks/blending preserve prior channels");
            require(std::fabs(image.depth[at]-distanceDepth(winningDistance))<=2.f/16777215.f,
                "front/equal owner proof observes the actual expected D24, not merely a missing metadata color");
            ++invalidatedPixels;
        } else {
            require(std::all_of(value.begin(),value.end(),[](float v){return std::isfinite(v);})&&value[3]==1&&
                value[2]>=1&&value[2]<=2&&value[2]==std::floor(value[2]),"surviving attachment owns finite actual provenance and one of its exact two triangle IDs");
            require(std::fabs(value[0])<1e-6f&&std::fabs(value[1])<1e-6f&&
                std::fabs(image.depth[at]-distanceDepth(1.f))<=2.f/16777215.f,"fronto-parallel source attachment retains its actual zero depth gradient and D24");
            if(inside) ++preservedPixels; else ++attachmentPixels;
        }
        if(inside) ++inner; else ++outer;
    }
    require(inner>0&&outer>0,"each targeted fixture observes both central D24 competition and independent surviving attachment pixels");
    ++cases; std::cout<<"[PASS] Geometry owner "<<label<<" center="<<inner<<" attachment="<<outer<<std::endl;
}
static void cacheBudget(ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto packet=generation({background()}); const ImpostorCacheReuseStamp stamp{1,1,1};
    const std::uint64_t canonical=std::uint64_t(side)*side*20,extended=std::uint64_t(side)*side*36;
    ImpostorCacheBudget budget; budget.maxEntries=budget.maxPending=budget.maxLineages=1;
    budget.maxAtlasBytes=canonical; require(budget.valid(),"canonical-only small atlas quota remains an otherwise valid actual cache budget");
    NativeImpostorCache limitedCache;
    require(limitedCache.create(device,queue,packet.identity.backend,budget)==S_OK&&
        limitedCache.invalidate(packet.identity.avatar,packet.identity.resource,stamp)==S_OK,
        "canonical-byte budget cache owns one exact requested source lineage");
    const auto before=base::accepted::info->GetNumStoredMessages(); ImpostorCacheRequestResult rejected;
    require(limitedCache.request(packet,stamp,nullptr,&rejected)==E_OUTOFMEMORY&&
        rejected.disposition==ImpostorCacheRequestDisposition::None&&limitedCache.stats().pendingProducers==0&&
        limitedCache.stats().residentImages==0&&limitedCache.stats().atlasBytes==0&&limitedCache.stats().ownedSourceBytes==0&&
        base::accepted::info->GetNumStoredMessages()==before,
        "depth attachment cannot allocate/record a thirty-six-byte atlas against a twenty-byte quota; rejection precedes native debug-producing calls");
    require(limitedCache.close()==S_OK,"pre-allocation quota rejection leaves no pending producer to drain");

    budget.maxAtlasBytes=extended; NativeImpostorCache exact;
    require(exact.create(device,queue,packet.identity.backend,budget)==S_OK&&
        exact.invalidate(packet.identity.avatar,packet.identity.resource,stamp)==S_OK,
        "exact extended atlas quota creates one independent cache owner");
    Microsoft::WRL::ComPtr<ID3D12Fence> gate;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1)),
        "actual cache metadata producer is held behind its authoritative native queue gate");
    const GateRelease release{gate.Get()};
    const auto start=base::accepted::info->GetNumStoredMessages(); ImpostorCacheRequestResult submitted;
    const auto requested=exact.request(packet,stamp,nullptr,&submitted);
    const auto end=base::accepted::info->GetNumStoredMessages();
    base::samplerSpans.emplace_back(start,end); base::clearSpans.emplace_back(start,end);
    require(requested==S_OK&&submitted.disposition==ImpostorCacheRequestDisposition::Submitted&&
        exact.stats().pendingProducers==1&&exact.stats().residentImages==0&&exact.stats().atlasBytes==extended&&
        exact.stats().pendingSourceBytes>0,"exact thirty-six-byte quota admits the real pending native metadata producer and charges every atlas byte");
    NativeImpostorAtlasImage image;
    require(exact.poll()==E_PENDING&&exact.acquire(packet.identity.avatar,packet.identity.resource,stamp,image)==S_FALSE&&
        !image.valid()&&!image.geometry(),"held cached source cannot expose metadata before actual source fence retirement");
    require(SUCCEEDED(gate->Signal(1)),"actual cache producer gate releases");
    CloudCommandContext marker;
    require(SUCCEEDED(marker.create(device,queue))&&SUCCEEDED(marker.begin())&&SUCCEEDED(marker.submit())&&SUCCEEDED(marker.wait(30000)),
        "real queue completion marker proves the cached producer has retired before publication polling");
    std::size_t published=0,discarded=0;
    require(exact.poll(&published,&discarded)==S_OK&&published==1&&!discarded&&
        exact.stats().pendingProducers==0&&exact.stats().residentImages==1&&exact.stats().atlasBytes==extended&&
        exact.acquire(packet.identity.avatar,packet.identity.resource,stamp,image)==S_OK&&image.valid()&&image.geometry(),
        "retired resident metadata atlas retains the exact extended-byte charge and publishes its immutable geometry lease");
    auto* const resource=image.geometry();
    require(exact.close()==S_OK&&exact.stats().atlasBytes==0&&exact.stats().pendingProducers==0&&
        image.valid()&&image.geometry()==resource,"cache close drops only its logical reservation while the copied actual metadata lease survives");
    verify(observe(device,queue,std::move(image),true),false,1,"exact cache quota and external metadata lease");
    ++cacheBudgetWitness;
}
static void gpu(ID3D12Device* device,ID3D12CommandQueue* queue) {
    cacheBudget(device,queue);
    verify(observe(device,queue,produce(device,queue,generation({background()}),true),true),false,1,"attachment-only winning metadata and held lease");
    for(unsigned kind=0;kind<3;++kind) for(float distance:{.75f,1.f,1.25f}) for(bool masked:{false,true}) {
        const auto packet=generation(deferredCase(kind,distance,masked));
        verify(observe(device,queue,produce(device,queue,packet)),distance<=1,distance,
            kind==0?(masked?"body mask0":"body full MRT"):(kind==1?(masked?"rigid mask0":"rigid full MRT"):(masked?"transparent blended mask0":"transparent blended full MRT")));
    }
    verify(observe(device,queue,produce(device,queue,generation({background(),deferred(2,.75f,true,true)}))),false,1,"deferred alpha rejection preserves depth owner");
    for(unsigned invocation=0;invocation<2;++invocation) for(float distance:{.75f,1.f}) {
        post::Eyes eyes; eyes[0]={eye(2.f)}; eyes[1]={eye(2.f)}; eyes[invocation]={eye(distance)};
        verify(observe(device,queue,produce(device,queue,generation({background()},&eyes))),true,distance,
            invocation==0?"post eye invocation0 front/equal mask0":"post eye invocation1 front/equal mask0"); ++postCases;
    }
    for(unsigned mode=0;mode<3;++mode) {
        post::Eyes eyes; for(auto& invocation:eyes) invocation={eye(.75f,mode!=0,mode!=1,mode==2)};
        verify(observe(device,queue,produce(device,queue,generation({background()},&eyes))),false,1,
            mode==0?"post depth-write-off preserves provenance":(mode==1?"post depth-test-off preserves provenance":"post alpha rejection preserves provenance")); ++postCases;
    }
    for(unsigned mode=0;mode<2;++mode) {
        auto image=produce(device,queue,generation({background()},nullptr,mode!=0,mode==0));
        require(image.valid()&&!image.geometry(),"no attachment or disabled depth never allocates/publishes optional geometry metadata"); ++nullCases;
    }
}
}

int main(int argc,char** argv) {
    try {
        namespace test=impostor_geometry_owner_test;
        test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
        require(argc==1,"geometry owner suite accepts only --cpu-only");
        Microsoft::WRL::ComPtr<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"geometry ownership uses actual D3D debug layer"); debug->EnableDebugLayer();
        Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
        require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"geometry ownership hardware factory");
        for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
            DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"geometry ownership adapter description");
            if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
            adapter.Reset();
        }
        require(device!=nullptr,"geometry ownership requires actual hardware"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
        require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"geometry ownership retains complete bounded debug diagnostics");
        legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
        D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
        require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"geometry ownership native source queue");
        test::gpu(device.Get(),queue.Get()); impostor_test::validateDebug();
        std::cout<<"[PASS] Geometry owner cases="<<test::cases<<" attachmentPixels="<<test::attachmentPixels<<" invalidated="<<test::invalidatedPixels
            <<" preserved="<<test::preservedPixels<<" postInvocations="<<test::postCases<<" heldProducer="<<test::heldProducer<<" heldConsumer="<<test::heldConsumer
            <<" nullOptional="<<test::nullCases<<" actualCacheBudget="<<test::cacheBudgetWitness
            <<" metadataFormat=RGBA32F metadataBytesPerTexel=16 canonicalSourceBytesPerTexel=20 totalVRAMBoundClaim=0 GLContexts=0 GLImageInputs=0"<<std::endl;
        return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<std::endl; return 1; }
}
