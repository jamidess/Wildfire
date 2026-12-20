// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <chrono>

// The live scene carries a world caster bank larger than the former avatar-only
// quota. Exercise that distinction with actual owned caster inputs, then prove
// retirement using a small real producer; the CPU fixture is never a GL image.
namespace impostor_post_test { namespace shadow_budget_fixture
{
static unsigned cpuChecks=0,heldProducerCases=0,secondShadowRejections=0,ordinaryPendingCases=0,colorPairs=0;
static std::uint64_t largeBankBytes=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }

static DirectionalShadowSnapshot largeCasters()
{
    constexpr unsigned count=9,maskSide=4096;
    std::array<DirectionalShadowMaskImage,count> masks;
    std::array<DirectionalShadowCasterSource,count> draws;
    std::array<GrassVertex,4> vertices{};
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    const std::array<std::array<float,3>,4> positions{{{{-1,-1,.25f}},{{-1,1,.25f}},{{1,-1,.25f}},{{1,1,.25f}}}};
    for(unsigned at=0;at<4;++at) { vertices[at].position=positions[at]; vertices[at].uv={{float(at/2),float(at%2)}}; }
    for(unsigned at=0;at<count;++at) {
        auto& mask=masks[at]; mask.resource=8120+at; mask.revision=1;
        mask.format=DirectionalShadowMaskFormat::R8; mask.filter=SkyTextureFilter::Point;
        mask.mips.push_back({maskSide,maskSide,std::vector<std::uint8_t>(std::size_t(maskSide)*maskSide,255)});
        auto& draw=draws[at]; draw.geometry.resource=8140+at; draw.geometry.revision=1;
        draw.geometry.vertices=vertices.data(); draw.geometry.vertexCount=vertices.size();
        draw.geometry.indices=indices.data(); draw.geometry.indexCount=indices.size();
        draw.maskImage=&mask; draw.state.mask=DirectionalShadowMask::LegacyMask; draw.state.cullEnabled=false;
        draw.matrices.modelView=draw.matrices.modelViewProjection=shadow_fixture::identity();
    }
    std::array<DirectionalShadowCascadeSource,4> cascades{};
    for(auto& cascade:cascades) cascade.complete=true;
    cascades[0].draws=draws.data(); cascades[0].drawCount=draws.size();
    DirectionalShadowSnapshot result;
    check(result.capture(shadow_fixture::parameters(),cascades)==GrassCheck::Ready,
        "large bank deep owns nine actual referenced authored R8 caster masks and complete cleared cascades");
    return result;
}

static ImpostorGenerationSource sealedSource(const ImpostorDirectionalShadowBankLease& lease,
    Id avatar=1701,Id resource=1702,Id generationId=1)
{
    const auto p=shadow_fixture::parameters();
    auto result=shadow_fixture::nativeSource(eyes(),lease.sharedSnapshot(),{{p,p}},{{37,29}});
    result.identity={avatar,resource,generationId,1703};
    for(auto& post:result.avatarPost) post.shadowBankLease=lease;
    return result;
}

static void deferred(ImpostorGenerationCapture& capture)
{
    check(capture.beginPass(ImpostorGenerationCapturePass::DeferredRigid)&&capture.endPass(0),
        "large bank collector explicitly witnesses empty deferred rigid phase");
    auto fixture=body()[0]; fixture.state.scope=AvatarDrawScope::ImpostorGeneration;
    check(capture.beginPass(ImpostorGenerationCapturePass::DeferredBody)&&
        capture.deferredDraw(91,1,fixture.draw(),fixture.pose)&&capture.endPass(1),
        "large bank collector owns ordinary body geometry under original avatar quota");
    check(capture.beginPass(ImpostorGenerationCapturePass::DeferredNoop)&&capture.endPass(0),
        "large bank collector witnesses required deferred no-op phase");
}
static ImpostorGenerationPostInputs inputs(const ImpostorDirectionalShadowBankLease& lease)
{
    const auto p=shadow_fixture::parameters(); ImpostorGenerationPostInputs result;
    result.lighting=shadow_fixture::lighting(p); result.hasPbr=true; result.pbr=alpha::accepted::probe();
    result.directionalShadowPermutation=true; result.shadowCasters=lease.sharedSnapshot(); result.shadowBankLease=lease;
    result.shadowParameters=p; result.shadowScreenResolution={{37,29}}; return result;
}
static void appendPost(ImpostorGenerationCapture& capture,ImpostorGenerationCapturePass phase,
    const ImpostorGenerationPostInputs& packet,Id firstSerial)
{
    check(capture.beginPass(phase,&packet),"separate source eye invocation admits exact sealed bank lease");
    const auto invocation=eyes()[0];
    for(std::size_t at=0;at<invocation.size();++at)
        check(capture.postDraw(91,firstSerial+at,invocation[at].draw(8230+at),invocation[at].pose),
            "large bank eye draw retains ordinary authored material and raw45 stream");
    check(capture.endPass(invocation.size()),"each large bank eye invocation finishes complete physical draw census");
}
static void cpu()
{
    const ImpostorGenerationCaptureLimits captureDefaults; const ImpostorCacheBudget cacheDefaults;
    check(captureDefaults.maxOwnedSourceBytes==128ull*1024*1024&&captureDefaults.maxTextureBytes==64ull*1024*1024&&
        captureDefaults.maxShadowSourceBytes==192ull*1024*1024&&cacheDefaults.maxPendingSourceBytes==64ull*1024*1024&&
        cacheDefaults.maxOwnedSourceBytes==256ull*1024*1024&&cacheDefaults.maxPendingShadowSourceBytes==384ull*1024*1024&&
        cacheDefaults.maxPendingShadowProducers==1&&captureDefaults.valid()&&cacheDefaults.valid(),
        "world shadow reservation is separate while original body/material/pending/resident quotas remain unchanged");
    for(unsigned mode=0;mode<4;++mode) {
        auto invalid=captureDefaults;
        invalid.maxShadowSourceBytes=mode==0?0:mode==1?192ull*1024*1024+1:1;
        if(mode<2) check(!invalid.valid(),"zero or above-hard-limit shadow collector budget rejects");
        else {
            auto bad=cacheDefaults;
            if(mode==2) bad.maxPendingShadowSourceBytes=384ull*1024*1024+1;
            else bad.maxPendingShadowProducers=2;
            check(!bad.valid(),"cache cannot expand shadow byte or simultaneous-producer hard bounds");
        }
    }
    auto caller=std::make_shared<DirectionalShadowSnapshot>(*shadow_fixture::casters(shadow_fixture::parameters()));
    std::uint64_t exact=0; check(impostorDirectionalShadowSourceBytes(*caller,exact)&&exact>0,
        "logical shadow source byte counter includes actual geometry, maps' draw tape and packet metadata");
    ImpostorDirectionalShadowBankLease smallBankLease;
    check(ImpostorDirectionalShadowBankLease::freeze(*caller,smallBankLease,exact)&&smallBankLease.valid()&&smallBankLease.logicalBytes()==exact&&
        smallBankLease.snapshot()!=caller.get(),"exact shadow source cap admits a private actually const deep-owned state");
    const auto retained=smallBankLease.snapshot();
    auto foreign=sealedSource(smallBankLease); for(auto& post:foreign.avatarPost) post.shadowCasters=caller;
    std::uint64_t ignored=99;
    check(!foreign.valid()&&!impostorCacheShadowSourceBytes(foreign,ignored)&&ignored==0,
        "caller mutable alias cannot masquerade as the sealed bank even with equal contents and identity");
    foreign={}; caller->clear(); caller.reset();
    check(smallBankLease.snapshot()==retained&&smallBankLease.snapshot()->ready()&&smallBankLease.snapshot()->draws().size()==4,
        "clearing caller mutable bank leaves its privately sealed source unchanged");
    auto rejected=smallBankLease;
    check(!ImpostorDirectionalShadowBankLease::freeze(*smallBankLease.snapshot(),rejected,exact-1)&&rejected.empty(),
        "one byte over specified bank quota fails atomically and clears prior output lease");
    check(ImpostorDirectionalShadowBankLease::freeze(*smallBankLease.snapshot(),smallBankLease,exact)&&smallBankLease.valid()&&smallBankLease.logicalBytes()==exact,
        "re-sealing a lease's own snapshot keeps prior state alive throughout source reads");
    for(std::uint64_t cap:{0ull,192ull*1024*1024+1}) {
        rejected=smallBankLease;
        check(!ImpostorDirectionalShadowBankLease::freeze(*smallBankLease.snapshot(),rejected,cap)&&rejected.empty(),
            "invalid freeze cap never retains caller's previous sealed output");
    }

    auto mutableLarge=largeCasters(); ImpostorDirectionalShadowBankLease largeBankLease;
    check(ImpostorDirectionalShadowBankLease::freeze(mutableLarge,largeBankLease),"representative world bank seals before collector ownership");
    largeBankBytes=largeBankLease.logicalBytes();
    check(largeBankBytes>128ull*1024*1024&&largeBankBytes<=192ull*1024*1024&&largeBankLease.snapshot()->textures().size()==9&&
        largeBankLease.snapshot()->draws().size()==9,"representative real bank exceeds former capture quota while fitting explicit world bank ceiling");
    mutableLarge.clear();
    const auto originalBody=generation(body(),eyes(),true); const auto largeSource=sealedSource(largeBankLease);
    std::uint64_t originalBytes=0,bodyBytes=0,shadowBytes=0;
    check(impostorCacheSourceBytes(originalBody,originalBytes)&&impostorCacheSourceBytes(largeSource,bodyBytes)&&
        originalBytes==bodyBytes&&impostorCacheShadowSourceBytes(largeSource,shadowBytes)&&shadowBytes==2*largeBankBytes&&
        bodyBytes<cacheDefaults.maxPendingSourceBytes&&shadowBytes<=cacheDefaults.maxPendingShadowSourceBytes,
        "both eye passes share one 2B shadow reservation and do not consume original avatar-only source budget");
    const auto packet=inputs(largeBankLease); ImpostorGenerationCaptureLimits limits;
    limits.maxShadowSourceBytes=largeBankBytes;
    ImpostorGenerationCapture capture;
    check(capture.arm(801,1703,limits)&&capture.begin({1701,1702,1,1703},91,{1,1,1},{base::side,base::side}),
        "exact large bank quota arms ordinary source collector with unchanged avatar caps");
    deferred(capture); appendPost(capture,ImpostorGenerationCapturePass::Post0,packet,2);
    check(capture.stats().ownedShadowSourceBytes==largeBankBytes&&capture.stats().frameShadowSourceBytes==largeBankBytes&&
        capture.remainingShadowSourceBytes()==0,"first actual source eye invocation reserves world bank once at exact boundary");
    appendPost(capture,ImpostorGenerationCapturePass::Post1,packet,4);
    check(capture.stats().ownedShadowSourceBytes==largeBankBytes&&capture.stats().frameShadowSourceBytes==largeBankBytes,
        "second physical source eye invocation shares immutable bank without another shadow reservation");
    ImpostorGenerationCensus census; census.complete=true; census.opaqueBodyDraws=1;
    census.postDeferredEyeDraws=census.postDeferredRepeatEyeDraws=2;
    check(capture.finish({1701,1702,1,1703},91,census)&&capture.stats().ownedShadowSourceBytes==largeBankBytes,
        "whole avatar final aggregation succeeds above former 128 MiB limit without bank copy or ordinary-budget inflation");
    ImpostorGenerationSource captured;
    check(capture.take(captured)&&captured.valid()&&captured.avatarPost[0].shadowCasters.get()==largeBankLease.snapshot()&&
        captured.avatarPost[1].shadowCasters.get()==largeBankLease.snapshot()&&
        captured.avatarPost[0].shadowBankLease.snapshot()==largeBankLease.snapshot()&&
        captured.avatarPost[1].shadowBankLease.snapshot()==largeBankLease.snapshot(),
        "collector output preserves exact observer lease address through both post packets and aggregation");
    check(capture.stats().ownedShadowSourceBytes==0&&capture.stats().frameShadowSourceBytes==largeBankBytes,
        "take transfers bank ownership while frame admission charge stays spent");
    check(capture.begin({1701,1702,2,1703},91,{2,1,1},{base::side,base::side}),
        "same frame may attempt a newer ordinary avatar generation after transferred output");
    deferred(capture);
    check(!capture.beginPass(ImpostorGenerationCapturePass::Post0,&packet)&&
        capture.stats().frameShadowSourceBytes==largeBankBytes&&capture.remainingShadowSourceBytes()==0,
        "new same-frame attempt cannot reuse already spent world bank reservation after take");
    capture.cancel();
    check(capture.stats().ownedShadowSourceBytes==0&&capture.stats().frameShadowSourceBytes==largeBankBytes,
        "cancel releases bank references without refunding cumulative source shadow frame quota");
    limits.maxShadowSourceBytes=largeBankBytes-1; ImpostorGenerationCapture over;
    check(over.arm(801,1703,limits)&&over.begin({1701,1702,1,1703},91,{1,1,1},{base::side,base::side}),
        "one-byte-over collector fixture owns same ordinary system body");
    deferred(over);
    check(!over.beginPass(ImpostorGenerationCapturePass::Post0,&packet)&&over.stats().failed&&
        over.stats().ownedShadowSourceBytes==0&&over.stats().frameShadowSourceBytes==0,
        "actual bank one byte above collector quota rejects before shadow ownership or reservation");
    ImpostorGenerationCapture bodyLimit;
    check(bodyLimit.arm(801,1703)&&bodyLimit.begin({1701,1702,1,1703},91,{1,1,1},{base::side,base::side})&&
        bodyLimit.beginPass(ImpostorGenerationCapturePass::DeferredRigid)&&
        !bodyLimit.reserveReadback(0,128ull*1024*1024+1)&&bodyLimit.stats().failed,
        "ordinary source readback above original 128 MiB quota still rejects independently of larger world bank allowance");
    std::cout<<"[PASS] Impostor shadow budget CPU="<<cpuChecks<<" representativeBankBytes="<<largeBankBytes
        <<" sealedObserverCollectorPointer=1 duplicatePostCharge=0 ordinaryBodyCapsUnchanged=1 nativeDevices=0 GLContexts=0"<<std::endl;
}

struct Gate
{
    Com<ID3D12Fence> fence; bool released=false;
    Gate(ID3D12Device* device,ID3D12CommandQueue* queue) {
        require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)))&&
            SUCCEEDED(queue->Wait(fence.Get(),1)),"shadow budget regression holds true native atlas producer queue");
    }
    void release() { require(!released&&SUCCEEDED(fence->Signal(1)),"test-only gate explicitly retires held native work"); released=true; }
    ~Gate() { if(!released&&fence) (void)fence->Signal(1); }
};
static HRESULT request(NativeImpostorCache& cache,const ImpostorGenerationSource& source,const ImpostorCacheStamp& stamp)
{
    const auto begin=base::accepted::info->GetNumStoredMessages(); const auto hr=cache.request(source,stamp);
    const auto end=base::accepted::info->GetNumStoredMessages();
    base::samplerSpans.emplace_back(begin,end); base::clearSpans.emplace_back(begin,end); return hr;
}
static HRESULT poll(NativeImpostorCache& cache,std::size_t* published=nullptr,std::size_t* discarded=nullptr)
{
    const auto begin=std::chrono::steady_clock::now(); const auto hr=cache.poll(published,discarded);
    require(std::chrono::steady_clock::now()-begin<std::chrono::seconds(1),
        "shadow reservation retirement polling remains nonblocking under actual held producer fence"); return hr;
}
static void drain(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&
        SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),
        "test-only direct queue drain follows held atlas producers' authoritative submission");
}
static void compareCached(ID3D12Device* device,ID3D12CommandQueue* queue,const NativeImpostorAtlasImage& image,
    const base::Image& expected)
{
    CloudCommandContext commands; std::array<CloudReadback,3> reads;
    require(image.valid()&&SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),
        "retired shadow budget producer publishes genuine private native source image");
    for(unsigned plane=0;plane<3;++plane) {
        auto* resource=image.color(plane);
        base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(reads[plane].create(device,resource,base::side,base::side))&&
            SUCCEEDED(reads[plane].record(commands.list(),resource)),"retired cache plane readback imports no GL image");
        base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"retired cached source readback consumer completes");
    unsigned visible=0;
    for(unsigned y=0;y<base::side;++y) for(unsigned x=0;x<base::side;++x) for(unsigned plane=0;plane<3;++plane) {
        Pixel actual{}; require(SUCCEEDED(reads[plane].copyRgbaPixel(x,y,actual)),"retired shadow cache typed source plane observation");
        const auto& reference=expected.planes[plane][y*base::side+x];
        for(unsigned lane=0;lane<4;++lane)
            require(std::isfinite(actual[lane])&&std::fabs(actual[lane]-reference[lane])<(plane<2?.0041f:.00006f),
                "real held-cache shadow output preserves unchanged independently rendered stock GL material bounds");
        if(plane==0) { require(actual[3]==reference[3],"cache final source coverage remains exact"); visible+=actual[3]==1; }
    }
    require(visible>0,"held shadow budget regression compares actual covered source pixels"); ++colorPairs;
}
static void gpu(base::Oracle& deferred,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    PostOracle post(true); SourceTargets target(deferred,true);
    const auto p=shadow_fixture::parameters(); const std::array<DirectionalShadowParameters,2> parameters{{p,p}};
    const auto expected=shadow_fixture::stockGenerate(deferred,post,target,eyes(),parameters,{{37,29}});
    for(unsigned closePending=0;closePending<2;++closePending) {
        auto caller=shadow_fixture::casters(p); ImpostorDirectionalShadowBankLease lease;
        require(ImpostorDirectionalShadowBankLease::freeze(*caller,lease),"held cache fixture seals one native owned caster bank");
        caller.reset(); std::weak_ptr<const DirectionalShadowSnapshot> weak=lease.sharedSnapshot();
        auto source=sealedSource(lease); auto second=sealedSource(lease,1801,1802);
        auto ordinary=generation(body(),eyes(),true); ordinary.identity={1901,1902,1,1703};
        std::uint64_t a=0,b=0,ordinaryBytes=0;
        require(impostorCacheSourceBytes(source,a)&&impostorCacheShadowSourceBytes(source,b)&&
            b==2*lease.logicalBytes()&&impostorCacheSourceBytes(ordinary,ordinaryBytes),
            "real cache test computes separate ordinary A and once-per-bank 2B reservations");
        if(!closePending) {
            ImpostorCacheBudget shortLimit; shortLimit.maxPendingShadowSourceBytes=b-1;
            NativeImpostorCache rejected;
            require(rejected.create(device,queue,1703,shortLimit)==S_OK,"one-byte-short cache fixture binds native backend without producer work");
            const auto before=base::accepted::info->GetNumStoredMessages();
            require(request(rejected,source,{1,1,1})==E_OUTOFMEMORY&&rejected.stats().pendingProducers==0&&
                rejected.stats().pendingShadowSourceBytes==0&&base::accepted::info->GetNumStoredMessages()==before&&
                rejected.close()==S_OK,"real source reservation one byte above cache cap rejects before native atlas allocation");
        }
        ImpostorCacheBudget limits;
        if(!closePending) limits.maxPendingShadowSourceBytes=b;
        else require(2*b<limits.maxPendingShadowSourceBytes,
            "second-producer count control has sufficient independent shadow byte capacity for two small actual banks");
        NativeImpostorCache cache;
        require(cache.create(device,queue,1703,limits)==S_OK,"bounded cache admits real shadow reservation within configured cap");
        Gate gate(device,queue); const ImpostorCacheStamp stamp{1,1,1};
        require(request(cache,source,stamp)==S_OK,"one real source-shadow atlas is submitted behind held producer gate");
        const auto held=cache.stats();
        require(held.pendingProducers==1&&held.pendingShadowProducers==1&&held.pendingSourceBytes==a&&
            held.ownedSourceBytes==a&&held.pendingShadowSourceBytes==b&&held.ownedShadowSourceBytes==b,
            "held true atlas producer charges ordinary packet and single world shadow bank independently");
        const auto messages=base::accepted::info->GetNumStoredMessages();
        require(request(cache,second,stamp)==E_OUTOFMEMORY&&cache.stats().pendingProducers==1&&
            cache.stats().pendingShadowSourceBytes==b&&cache.stats().ownedShadowSourceBytes==b&&
            base::accepted::info->GetNumStoredMessages()==messages,
            "second shadow producer rejects before native allocation without changing held reservation");
        ++secondShadowRejections;
        require(request(cache,ordinary,stamp)==S_OK&&cache.stats().pendingProducers==2&&
            cache.stats().pendingShadowProducers==1&&cache.stats().pendingSourceBytes==a+ordinaryBytes&&
            cache.stats().pendingShadowSourceBytes==b,
            "ordinary avatar producer still fits its unchanged pending quota while one world shadow producer is held");
        ++ordinaryPendingCases;
        source={}; second={}; ordinary={}; lease={};
        std::size_t published=99,discarded=99;
        require(poll(cache,&published,&discarded)==E_PENDING&&published==0&&discarded==0&&!weak.expired()&&
            cache.stats().pendingShadowSourceBytes==b,"held atlas owns sealed bank after all mutable caller/source packets expire");
        NativeImpostorAtlasImage image;
        require(cache.acquire(1701,1702,stamp,image)==S_FALSE&&!image.valid(),"unretired shadow producer cannot publish an image lease");
        if(closePending) {
            require(cache.invalidate(1701,1702,{2,1,1})==S_OK&&cache.close()==E_PENDING&&
                cache.stats().pendingProducers==2&&cache.stats().pendingShadowSourceBytes==b&&!weak.expired(),
                "dirty close revokes acquisition yet retains real shadow charge and bank until actual producer retirement");
            require(poll(cache)==E_PENDING&&cache.stats().pendingShadowSourceBytes==b,
                "closed pending cache cannot refund world shadow charge from timeout or stale publication status");
        }
        gate.release(); drain(device,queue);
        require(poll(cache,&published,&discarded)==S_OK&&cache.stats().pendingProducers==0&&
            cache.stats().pendingShadowProducers==0&&cache.stats().pendingShadowSourceBytes==0&&
            cache.stats().ownedShadowSourceBytes==0&&weak.expired(),
            "single authoritative producer retirement releases bank and transient charge including stale closed work");
        if(closePending) require(published==0&&discarded==2&&cache.stats().residentImages==0,
            "closed retired shadow and ordinary producers discard without reviving cache publications");
        else {
            require(published==2&&discarded==0&&cache.stats().residentImages==2&&cache.stats().ownedSourceBytes==a+ordinaryBytes&&
                cache.acquire(1701,1702,stamp,image)==S_OK&&image.valid(),
                "retired shadow cache image remains published while residency owns only original avatar packet reservation");
            compareCached(device,queue,image,expected);
            const auto quad=base::billboard(image); base::GlTargets terminal(deferred,false); terminal.bind(); deferred.terminalDraw(quad,target);
            require(cache.close()==S_OK,"completed cache closes without borrowing cached image consumer ownership");
            base::compareTerminal(base::consume(device,queue,base::frame({quad}),true),terminal.read(),
                "sole cached consumer survives world bank retirement and cache close through its true final fence");
        }
        ++heldProducerCases;
    }
    std::cout<<"[PASS] Impostor shadow budget GPU heldProducerCases="<<heldProducerCases
        <<" secondShadowRejections="<<secondShadowRejections<<" ordinaryPendingCases="<<ordinaryPendingCases
        <<" independentColorPairs="<<colorPairs<<" exactPendingCap=1 staleCloseRetirement=1 sourceBankShared=1"
        <<" GLShadowOrAtlasUploadsToNative=0 originalBounds=.0041/.00006"<<std::endl;
}
} }
