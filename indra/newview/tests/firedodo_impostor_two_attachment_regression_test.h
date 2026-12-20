// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_impostor_world_warm_request.h"

// Included after the SIMPLE source fixture. These two borrowed root cookies
// enter the real collector; only its deep-owned output enters the native cache.
// The independent stock GL source never supplies rendered pixels to D3D12.
namespace impostor_two_attachment_test
{
namespace source=impostor_simple_attachment_test;
namespace base=impostor_test;
using Image=base::Image;
using Pixel=base::Pixel;
using Pass=ImpostorGenerationCapturePass;
constexpr Id sourceFrame=801,backend=1703,mainFrame=802;
constexpr std::uintptr_t avatarCookie=88001;
constexpr std::array<std::uintptr_t,2> rootCookies{{88011,88012}};
static unsigned cpuChecks=0,sourcePairs=0,planarPairs=0,heldSources=0,soleConsumers=0,planarSpecularPixels=0;
static std::array<unsigned,2> rootPixels{},omittedPixels{},wrongPosePixels{};
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }

static source::Case authored()
{
    source::Case result(1);
    result.faces={source::Face(0,1),source::Face(1,1)};
    // Separate effective models, materials and specular strengths. Both roots
    // contribute visible pixels while still overlapping the avatar silhouette.
    result.faces[0].image=frozen_pbr::texture(88101,{{.73f,.13f,.21f,1}});
    auto& right=result.faces[1];
    right.pose.modelView=source::identity(); right.pose.modelView[3]=.65f; right.pose.modelView[11]=-1.5f;
    right.pose.modelViewProjection=source::multiply(source::projection(),right.pose.modelView);
    for(unsigned at=0;at<4;++at) right.vertices[at].position={{at%2?.35f:-.35f,at/2?.45f:-.45f,0}};
    right.image=frozen_pbr::texture(88102,{{.12f,.63f,.23f,1}});
    for(auto& draw:result.body) draw.state.scope=AvatarDrawScope::ImpostorGeneration;
    return result;
}

static bool collect(const source::Case& selected,const std::array<std::uintptr_t,2>& roots,
    ImpostorGenerationSource& output)
{
    output={}; ImpostorGenerationCapture collector;
    const ImpostorIdentity identity{1701,1702,1,backend}; const ImpostorCacheStamp stamp{1,1,1};
    const auto camera=source::camera(sourceFrame);
    ImpostorGenerationCaptureFlags flags; flags.approvedSimpleAttachmentCookies=roots;
    flags.attachmentDraws=flags.approvedSimpleAttachmentCount();
    require(collector.arm(sourceFrame,backend)&&collector.begin(identity,avatarCookie,stamp,{base::side,base::side},flags,&camera),
        "real collector admits exact bounded root membership before source ownership");
    require(!selected.faces.empty()&&selected.faces.size()<=roots.size()&&collector.beginPass(Pass::DeferredSimple),
        "both root draws enter one physical SIMPLE prefix before avatar geometry");
    Id serial=0; ImpostorGenerationCensus census; census.complete=true;
    for(std::size_t at=0;at<selected.faces.size();++at) {
        const auto& face=selected.faces[at]; const auto draw=face.draw();
        require(collector.simpleAttachmentDraw(avatarCookie,++serial,roots[at],draw,face.pose,face.state),
            "each actual SIMPLE draw is attributed to its distinct approved root cookie");
        ++census.simpleAttachmentDraws;
    }
    require(collector.endPass(selected.faces.size()),"physical source prefix owns every executed draw");
    for(const auto pass:{Pass::DeferredRigid,Pass::DeferredBody}) {
        require(collector.beginPass(pass),"all ordinary avatar source boundaries remain physically observed");
        std::size_t count=0;
        for(const auto& fixture:selected.body) if(fixture.pose.body==(pass==Pass::DeferredBody)) {
            const auto draw=fixture.draw();
            require(collector.deferredDraw(avatarCookie,++serial,draw,fixture.pose),"source collector owns unchanged rigid/body input");
            ++count; census.opaqueBodyDraws+=fixture.pose.body; census.rigidEyeDraws+=!fixture.pose.body;
        }
        require(collector.endPass(count),"rigid/body physical and owned source census match");
    }
    require(collector.beginPass(Pass::DeferredNoop)&&collector.endPass(0),"source no-op boundary remains explicit");
    for(const auto pass:{Pass::Post0,Pass::Post1})
        require(collector.beginPass(pass,nullptr,true)&&collector.endPass(0),
            "accepted source route witnesses both empty post passes without stale alpha-program eyes");
    if(!collector.finish(identity,avatarCookie,census)) return false;
    ImpostorCacheStamp returned;
    require(collector.take(output,returned)&&returned==stamp&&output.valid()&&!output.hasAvatarPost&&
        !output.census.postDeferredEyeDraws&&!output.census.postDeferredRepeatEyeDraws,
        "only complete two-root collector output and explicitly empty post packages enter native generation");
    return true;
}

static void cpu()
{
    auto selected=authored(); ImpostorGenerationSource packet;
    check(collect(selected,rootCookies,packet)&&packet.census.simpleAttachmentDraws==2&&
        packet.simpleAttachment.draws().size()==2&&packet.simpleAttachment.textures().size()==2,
        "two different root materials and models survive complete source collection");
    const auto prior=packet.simpleAttachmentView.matrices[1].modelView;
    selected.faces[1].pose.modelView[3]=99; selected.faces[1].vertices[0].position[0]=99;
    selected.faces[1].image.mips[0].bytes[0]=0;
    check(packet.valid()&&packet.simpleAttachmentView.matrices[1].modelView==prior&&
        packet.simpleAttachment.vertices()[4].position[0]!=99,
        "two-root native source geometry, material and effective transforms outlive caller mutation");
    auto missing=authored(); missing.faces.resize(1);
    check(!collect(missing,rootCookies,packet)&&!packet.valid(),
        "owning root A alone cannot certify root B even with otherwise complete avatar and empty post phases");
    check(collect(missing,{{rootCookies[0],0}},packet)&&packet.census.simpleAttachmentDraws==1,
        "existing one-root source still passes the same collector and empty-post policy");
    std::cout<<"[PASS] TWO_SIMPLE_ROOTS CPU="<<cpuChecks<<" devices=0 GLContexts=0 sourceCollector=1 emptyPosts=1\n";
}

static Image stockGenerate(base::Oracle& deferred,source::SimpleOracle& simple,
    base::GlTargets& target,const source::Case& selected)
{
    target.bind(); for(const auto& face:selected.faces) simple.draw(face);
    for(const auto& fixture:selected.body) deferred.draw(fixture);
    // Same unchanged stock mask after deferred geometry. Neither source post
    // invocation draws eyes on the accepted route; there is no pixel cleanup.
    impostor_post_test::mask(deferred);
    require(glGetError()==GL_NO_ERROR&&base::gl::errors==0,"independent two-root stock source is error-free");
    return target.read();
}

struct QueueGate {
    Microsoft::WRL::ComPtr<ID3D12Fence> fence; bool released=false;
    QueueGate(ID3D12Device* device,ID3D12CommandQueue* queue) {
        require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)))&&
            SUCCEEDED(queue->Wait(fence.Get(),1)),"test gate holds actual two-root producer queue");
    }
    void release() { require(!released&&SUCCEEDED(fence->Signal(1)),"release exact two-root test queue gate"); released=true; }
    ~QueueGate() { if(!released&&fence) (void)fence->Signal(1); }
};
static void drain(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&
        SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"explicit test fence retires real two-root cache source");
}
static Image readSource(ID3D12Device* device,ID3D12CommandQueue* queue,const NativeImpostorAtlasImage& image)
{
    CloudCommandContext commands; require(image.valid()&&image.depth()&&
        SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"retired cache lease owns original native source D24");
    std::array<CloudReadback,3> colors; base::Depth24Readback depth;
    for(unsigned plane=0;plane<3;++plane) {
        auto* texture=image.color(plane); base::transition(commands.list(),texture,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(colors[plane].create(device,texture,base::side,base::side))&&
            SUCCEEDED(colors[plane].record(commands.list(),texture)),"retired native two-root material observation");
        base::transition(commands.list(),texture,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    base::transition(commands.list(),image.depth(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    depth.record(device,commands.list(),image.depth());
    base::transition(commands.list(),image.depth(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"native source observation retires before CPU maps");
    Image result; result.depth=depth.read();
    for(unsigned y=0;y<base::side;++y) for(unsigned x=0;x<base::side;++x) for(unsigned plane=0;plane<3;++plane)
        require(SUCCEEDED(colors[plane].copyRgbaPixel(x,y,result.planes[plane][y*base::side+x])),"native two-root source pixel copy");
    return result;
}

static void comparePlanar(const Image& actual,const Image& expected,const char* label)
{
    // The stock terminal copies its source specular plane, including genuine
    // SIMPLE vertex-alpha specular/environment strength. The avatar-only base
    // fixture's additional specular==zero assertion does not apply here.
    // This existing attachment comparator still checks every component of all
    // four independently rasterized GL/native planes at the original bounds.
    source::compare(actual,expected,label);
    unsigned specular=0;
    for(unsigned at=0;at<base::side*base::side;++at) if(expected.depth[at]<1) {
        require(actual.planes[0][at][3]==0&&std::fabs(actual.planes[2][at][3]-.34f)<.00006f&&actual.planes[3][at]==Pixel{},
            "ordinary two-root terminal preserves stock alpha0/atmosphere flag/emissive0 without discarding source specular");
        specular+=expected.planes[1][at]!=Pixel{};
    }
    require(specular>0,"independent stock terminal retains visible SIMPLE source specular strength");
    planarSpecularPixels+=specular;
}

static void run(base::Oracle& deferred,source::SimpleOracle& simple,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto selected=authored(); ImpostorGenerationSource packet; require(collect(selected,rootCookies,packet),"complete two-root collector source");
    base::GlTargets atlas(deferred,true); const auto expected=stockGenerate(deferred,simple,atlas,selected);
    auto cache=std::make_unique<NativeImpostorCache>(); ImpostorCacheBudget budget; budget.maxEntries=1; budget.maxPending=1;
    require(cache->create(device,queue,backend,budget)==S_OK,"two-root ordinary source uses actual bounded native cache");
    const auto identity=packet.identity; const ImpostorCacheStamp stamp{1,1,1};
    ImpostorWorldWarmRequest coordinator;
    require(coordinator.arm(sourceFrame-1,backend,avatarCookie,100)&&coordinator.claimSource(sourceFrame,101),
        "ordinary cold-source coordinator claims exactly one new source");
    QueueGate sourceGate(device,queue); const auto diagnostics=base::accepted::info->GetNumStoredMessages();
    const auto submitted=cache->request(packet,stamp);
    base::samplerSpans.emplace_back(diagnostics,base::accepted::info->GetNumStoredMessages());
    base::clearSpans.emplace_back(diagnostics,base::accepted::info->GetNumStoredMessages());
    require(submitted==S_OK&&coordinator.submitted(sourceFrame,avatarCookie,identity,true),"collector output submits once into actual ordinary native cache");
    packet={}; NativeImpostorAtlasImage image; Id pendingFrame=0;
    require(cache->pendingSource(identity,stamp,&pendingFrame)&&pendingFrame==sourceFrame&&
        cache->acquire(identity.avatar,identity.resource,stamp,image)==S_FALSE&&!image.valid()&&cache->poll()==E_PENDING&&
        coordinator.poll(sourceFrame,backend,avatarCookie,identity,false,102)==ImpostorWorldWarmPoll::Waiting,
        "held producer cannot publish or authorize ordinary consumption after borrowed source data expires");
    sourceGate.release(); drain(device,queue); std::size_t published=0,discarded=0;
    require(cache->poll(&published,&discarded)==S_OK&&published==1&&!discarded&&
        cache->acquire(identity.avatar,identity.resource,stamp,image)==S_OK&&image.valid()&&image.simpleAttachmentDrawCount()==2&&
        coordinator.poll(mainFrame,backend,avatarCookie,identity,true,103)==ImpostorWorldWarmPoll::Ready,
        "one authoritative retirement publishes both roots for exact later ordinary main frame"); ++heldSources;
    base::compareAtlas(readSource(device,queue,image),expected,"two-root collector/cache source with empty post passes"); ++sourcePairs;
    auto draw=base::billboard(image,.47f); draw.state.cullEnabled=false;
    require(!draw.depthCamera.enabled&&coordinator.activeRenderFrame(mainFrame,avatarCookie),"two-root ordinary consumer remains planar without self override");
    base::GlTargets target(deferred,false); target.bind(); deferred.terminalDraw(draw,atlas); const auto terminalExpected=target.read();
    auto frame=base::frame({draw}); frame.frame=mainFrame;
    image={}; draw.image={}; require(cache->close()==S_OK,"caller cache may close after transferring sole source lease to pending frame"); cache.reset();
    const auto actual=base::consume(device,queue,std::move(frame),true);
    comparePlanar(actual,terminalExpected,"two-root ordinary planar consumer after cache/caller destruction"); ++planarPairs; ++soleConsumers;
    require(coordinator.consumed()&&!coordinator.active(),"ordinary two-root retry is consumed exactly once");
    // Omission controls use independently generated GL atlases and independently
    // collected/native sources. The surviving root must also remain unchanged.
    for(unsigned root=0;root<2;++root) {
        auto omitted=selected; omitted.faces.erase(omitted.faces.begin()+root);
        base::GlTargets without(deferred,true); const auto glOmitted=stockGenerate(deferred,simple,without,omitted);
        ImpostorGenerationSource omittedSource; require(collect(omitted,{{rootCookies[1-root],0}},omittedSource),"one-root omission control stays completely admitted");
        const auto nativeOmitted=source::spatial::produce(device,queue,omittedSource);
        base::compareAtlas(nativeOmitted.pixels,glOmitted,"independent root omission control retains original source bounds"); ++sourcePairs;
        auto omittedDraw=base::billboard(nativeOmitted.image,.47f); omittedDraw.state.cullEnabled=false;
        target.bind(); deferred.terminalDraw(omittedDraw,without); const auto glTerminal=target.read();
        const auto nativeTerminal=base::consume(device,queue,base::frame({omittedDraw}));
        comparePlanar(nativeTerminal,glTerminal,"independent root omission ordinary planar control"); ++planarPairs;
        omittedPixels[root]=source::differences(expected,nativeOmitted.pixels);
        rootPixels[root]=source::differences(terminalExpected,nativeTerminal);
        require(omittedPixels[root]&&rootPixels[root],"each distinct root contributes measurable source and ordinary planar pixels");
        auto wrong=selected; wrong.faces[root].pose.modelView[3]+=.55f;
        wrong.faces[root].pose.modelViewProjection=source::multiply(source::projection(),wrong.faces[root].pose.modelView);
        base::GlTargets moved(deferred,true); const auto glMoved=stockGenerate(deferred,simple,moved,wrong);
        ImpostorGenerationSource wrongSource; require(collect(wrong,rootCookies,wrongSource),"wrong-pose control still owns complete two-root membership");
        const auto nativeWrong=source::spatial::produce(device,queue,wrongSource);
        base::compareAtlas(nativeWrong.pixels,glMoved,"independent changed root pose control retains original source bounds"); ++sourcePairs;
        wrongPosePixels[root]=source::differences(expected,nativeWrong.pixels);
        require(wrongPosePixels[root]>0,"each root effective transform independently changes actual native source pixels");
    }
    std::cout<<"[PASS] TWO_SIMPLE_ROOTS sourcePairs="<<sourcePairs<<" planarPairs="<<planarPairs
        <<" rootPlanarPixels="<<rootPixels[0]<<","<<rootPixels[1]<<" omittedSourcePixels="<<omittedPixels[0]<<","<<omittedPixels[1]
        <<" wrongPoseSourcePixels="<<wrongPosePixels[0]<<","<<wrongPosePixels[1]<<" heldSources="<<heldSources<<" soleConsumers="<<soleConsumers
        <<" retainedPlanarSpecularPixels="<<planarSpecularPixels
        <<" sourceCollector=1 rootCount=2 emptyPosts=1 selfOverride=0 preserveDepth=0 mainExclusionClaim=0 viewerClassificationClaim=0"
        <<" originalMaterialBounds=.0041/.00006 originalD24Steps=2 originalD32Bound=.00002 GLAtlasUploadsToNative=0 imageFiltering=0\n";
}
}
