// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define main impostorDepthCaptureUnusedGenerationMain
#include "firedodo_impostor_generation_capture_test.cpp"
#undef main

namespace impostor_depth_capture_test
{
using namespace firedodo_native;
namespace baseline=impostor_generation_capture_test;
static unsigned checks=0;
static void check(bool value,const char* reason) { ++checks; if(!value) throw std::runtime_error(reason); }
struct CameraStacks
{
    std::array<float,16> projection{{2,0,0,0, 0,3,0,0, .25f,-.2f,-257.f/255.f,-1, 0,0,-512.f/255.f,0}};
    std::array<float,16> view{{1,0,0,0, 0,1,0,0, 0,0,1,0, -10,-20,-30,1}};
    std::array<double,3> origin{{1000000.25,2000000.5,0}};
    std::array<float,3> anchor{{10,20,28}};
};
static ImpostorDepthCamera camera(CameraStacks& stacks)
{
    ImpostorDepthCamera output;
    check(makeImpostorDepthCameraFromOpenGL(baseline::frame,baseline::extent,stacks.projection,stacks.view,
        stacks.origin,stacks.anchor,output),"actual capture conversion admits installed source stacks");
    return output;
}
static void metadata()
{
    CameraStacks stacks; auto observed=camera(stacks);
    check(observed.enabled && observed.validFor(baseline::frame,baseline::extent),"owned camera frame and source extent exact");
    check(observed.projection[2]==.25f && observed.projection[6]==-.2f &&
        observed.projection[14]==-1 && observed.view[3]==-10 && observed.view[7]==-20 && observed.view[11]==-30,
        "capture transposes installed GL stacks once and preserves raw view translation");
    check(std::abs(observed.projection[10]+256.f/255.f)<1e-6f &&
        std::abs(observed.projection[11]+256.f/255.f)<1e-6f,"capture remaps only projection clip depth to native zero-to-one");
    const auto wanted=impostorDepthMultiply(observed.projection,observed.view);
    ImpostorDepthCamera main;
    check(makeImpostorDepthCameraFromOpenGL(baseline::frame+1,{1920,1080},stacks.projection,stacks.view,
        stacks.origin,stacks.anchor,main,&wanted),"main capture proves actual installed camera against linked native MVP");
    auto wrong=wanted; wrong[0]+=.05f; const auto saved=main;
    check(!makeImpostorDepthCameraFromOpenGL(baseline::frame+1,{1920,1080},stacks.projection,stacks.view,
        stacks.origin,stacks.anchor,main,&wrong) && main.projection==saved.projection && main.frame==saved.frame,
        "foreign actual linked main MVP rejects without mutating output");
    stacks.projection.fill(0); stacks.view.fill(0); stacks.origin.fill(0); stacks.anchor.fill(0);
    check(observed.projection[0]==2 && observed.view[3]==-10 && observed.coordinateOrigin[0]==1000000.25 && observed.anchor[2]==28,
        "camera metadata deep owns all caller arrays and global coordinate origin precision");
    check(impostorDepthAnchorMatchesCorners(observed,{{9,18,28}},{{11,22,28}}),"actual emitted opposite corners retain source unnormalized axes");
    check(!impostorDepthAnchorMatchesCorners(observed,{{9,18,28}},{{11,22,29}}),"changed emitted quad anchor cannot masquerade as camera anchor");
    check(!impostorDepthAnchorMatchesCorners(observed,{{std::numeric_limits<float>::infinity(),18,28}},{{11,22,28}}),"nonfinite emitted quad anchor rejected");
    ImpostorDepthCamera disabled;
    check(!impostorDepthAnchorMatchesCorners(disabled,{{9,18,28}},{{11,22,28}}),"inactive planar camera cannot pass active depth anchor proof");
    for(unsigned mode=0;mode<8;++mode) {
        CameraStacks bad; Id frame=baseline::frame; Extent extent=baseline::extent;
        if(mode==0) bad.projection[0]=std::numeric_limits<float>::quiet_NaN();
        else if(mode==1) bad.view[0]=2;
        else if(mode==2) bad.view[15]=0;
        else if(mode==3) bad.origin[1]=std::numeric_limits<double>::infinity();
        else if(mode==4) bad.anchor[2]=std::numeric_limits<float>::infinity();
        else if(mode==5) frame=0;
        else if(mode==6) extent={0,16};
        else bad.projection[11]=1;
        auto output=observed;
        check(!makeImpostorDepthCameraFromOpenGL(frame,extent,bad.projection,bad.view,bad.origin,bad.anchor,output) &&
            output.frame==observed.frame && output.projection==observed.projection,"malformed installed stack metadata rejects atomically");
    }
}
static void animatedBoundsAnchor()
{
    CameraStacks stacks; const auto source=camera(stacks);
    const auto mainMvp=impostorDepthMultiply(source.projection,source.view);
    ImpostorDepthCamera main;
    check(makeImpostorDepthCameraFromOpenGL(baseline::frame+1,{1920,1080},stacks.projection,stacks.view,
        stacks.origin,stacks.anchor,main,&mainMvp),"later main camera keeps physical root independent of animated bounds");
    const std::array<float,3> sourceCenter{{10,20,28.25f}},currentCenter{{10,20,28.75f}};
    check(impostorDepthQuadCenterMatchesCorners(source,sourceCenter,{{9,18,28.25f}},{{11,22,28.25f}}),
        "source animated bounds center is proved separately from physical root");
    check(impostorDepthQuadCenterMatchesCorners(main,currentCenter,{{9,18,28.75f}},{{11,22,28.75f}}),
        "later actual emitted quad admits its current changed animated bounds offset");
    check(main.anchor==source.anchor && main.anchor!=currentCenter,
        "animated bounds offset never changes the exact physical-root anchor contract");
    check(!impostorDepthQuadCenterMatchesCorners(main,sourceCenter,{{9,18,28.75f}},{{11,22,28.75f}}),
        "stale source bounds center cannot certify the later physical emitted quad");
    constexpr std::array<float,16> texture{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    ImpostorDepthReprojection output; std::string diagnostic;
    check(buildImpostorDepthReprojection(source,main,mainMvp,texture,output,&diagnostic),
        "unchanged physical root and camera origin permit reprojection despite animated quad-center change");
    auto movedRoot=main; movedRoot.anchor[0]+=.25f;
    check(!buildImpostorDepthReprojection(source,movedRoot,mainMvp,texture,output,&diagnostic) &&
        diagnostic=="impostor-depth-coordinate-origin-or-anchor-changed",
        "true physical avatar translation remains rejected after separating animated bounds");
    auto movedCamera=main; movedCamera.view[3]-=.25f;
    const auto movedMvp=impostorDepthMultiply(movedCamera.projection,movedCamera.view);
    check(!buildImpostorDepthReprojection(source,movedCamera,movedMvp,texture,output,&diagnostic) &&
        diagnostic=="impostor-depth-camera-origin-moved","physical camera translation remains rejected with an unchanged root");
    auto invalidCenter=currentCenter; invalidCenter[0]=std::numeric_limits<float>::quiet_NaN();
    check(!impostorDepthQuadCenterMatchesCorners(main,invalidCenter,{{9,18,28.75f}},{{11,22,28.75f}}),
        "nonfinite current animated bounds center cannot pass emitted-quad ownership proof");
}
static Id deferred(ImpostorGenerationCapture& capture,const baseline::Ticket& ticket,const ImpostorDepthCamera& camera,bool mismatch=false)
{
    Id serial=1;
    check(capture.beginPass(ImpostorGenerationCapturePass::DeferredRigid),"depth source rigid phase begins");
    for(unsigned eye=0;eye<2;++eye) {
        baseline::Body rigid; rigid.matrices.body=false; rigid.matrices.modelViewProjection=camera.projection;
        check(capture.deferredDraw(ticket.cookie,serial++,rigid.draw(),rigid.matrices),"owned rigid stream remains separate from source body camera proof");
    }
    check(capture.endPass(2) && capture.beginPass(ImpostorGenerationCapturePass::DeferredBody),"depth source body follows exact rigid census");
    baseline::Body body; body.matrices.modelViewProjection=camera.projection;
    if(mismatch) body.matrices.modelViewProjection[0]+=.05f;
    const bool accepted=capture.deferredDraw(ticket.cookie,serial++,body.draw(),body.matrices);
    check(accepted!=mismatch,"each actual body linked projection must match source camera before ownership");
    if(mismatch) return serial;
    check(capture.endPass(1) && capture.beginPass(ImpostorGenerationCapturePass::DeferredNoop) && capture.endPass(0),
        "depth source completes actual deferred phases including no-op");
    return serial;
}
static Id post(ImpostorGenerationCapture& capture,const baseline::Ticket& ticket,const ImpostorDepthCamera& camera,
    Id serial,unsigned index,bool mismatch=false)
{
    // Retain the supported legacy physical-post route for per-eye projection
    // negatives. A default packet selects modern lighting without its owned
    // probe inputs, and would reject before the eye projection is exercised.
    const auto inputs=baseline::classicPostInputs();
    check(inputs.valid(baseline::frame),"depth eye projection fixture owns a complete explicit classic post packet");
    check(capture.beginPass(index?ImpostorGenerationCapturePass::Post1:ImpostorGenerationCapturePass::Post0,&inputs),"depth source independent actual eye invocation");
    for(unsigned eye=0;eye<2;++eye) {
        baseline::Eye value; value.matrices.modelViewProjection=camera.projection;
        if(mismatch && eye==0) value.matrices.modelViewProjection[5]+=.05f;
        const bool accepted=capture.postDraw(ticket.cookie,serial++,value.draw(),value.matrices);
        check(accepted!=mismatch,"post eye linked projection remains tied to owned source camera");
        if(mismatch) return serial;
    }
    check(capture.endPass(2),"depth source eye invocation exact census"); return serial;
}
static void collector()
{
    CameraStacks stacks; const auto original=camera(stacks); auto incoming=original;
    NativeImpostorRegistry registry; const auto ticket=baseline::ticket(registry);
    ImpostorGenerationCapture capture;
    check(capture.arm(baseline::frame,baseline::backend) &&
        capture.begin(ticket.identity,ticket.cookie,ticket.stamp,baseline::extent,{},&incoming),"collector opts into owned source camera metadata");
    incoming.projection.fill(0); incoming.view.fill(0); // caller data may die after begin
    incoming.coordinateOrigin.fill(0); incoming.anchor.fill(0);
    auto serial=deferred(capture,ticket,original);
    serial=post(capture,ticket,original,serial,0); (void)post(capture,ticket,original,serial,1);
    check(capture.finish(ticket.identity,ticket.cookie,baseline::census(false)),"complete source with camera metadata finalizes once");
    ImpostorGenerationSource result; ImpostorCacheStamp stamp;
    check(capture.take(result,stamp) && result.valid() && result.depthCamera.enabled &&
        result.depthCamera.projection==original.projection && result.depthCamera.view==original.view &&
        result.depthCamera.coordinateOrigin==original.coordinateOrigin && result.depthCamera.anchor==original.anchor,
        "finished native source owns original camera metadata through collector work retirement");
    check(!capture.take(result,stamp),"depth source cannot be taken a second time");
    for(unsigned mode=0;mode<6;++mode) {
        NativeImpostorRegistry badRegistry; const auto selected=baseline::ticket(badRegistry);
        ImpostorGenerationCapture rejected; auto bad=original;
        if(mode==0) bad.enabled=false;
        else if(mode==1) ++bad.frame;
        else if(mode==2) bad.extent={8,16};
        else if(mode==3) bad.view[0]=2;
        else if(mode==4) bad.coordinateOrigin[2]=std::numeric_limits<double>::quiet_NaN();
        else bad.anchor[0]=std::numeric_limits<float>::infinity();
        check(rejected.arm(baseline::frame,baseline::backend) &&
            !rejected.begin(selected.identity,selected.cookie,selected.stamp,baseline::extent,{},&bad) &&
            !rejected.active() && rejected.stats().deferredDraws==0,"invalid optional source camera rejects before geometry/material ownership");
        ImpostorGenerationSource output; ImpostorCacheStamp outputStamp;
        check(!rejected.take(output,outputStamp),"rejected source camera cannot publish partial source");
    }
    for(unsigned phase=0;phase<2;++phase) {
        NativeImpostorRegistry badRegistry; const auto selected=baseline::ticket(badRegistry); ImpostorGenerationCapture rejected;
        check(rejected.arm(baseline::frame,baseline::backend) &&
            rejected.begin(selected.identity,selected.cookie,selected.stamp,baseline::extent,{},&original),"projection-negative source begins with actual owned camera");
        auto next=deferred(rejected,selected,original,phase==0);
        if(phase==1) (void)post(rejected,selected,original,next,0,true);
        ImpostorGenerationSource output; ImpostorCacheStamp outputStamp;
        check(rejected.stats().failed && rejected.diagnostic()==(phase==0?
            "deferred-body-projection-does-not-match-source-depth-camera":"post-eye-projection-does-not-match-source-depth-camera") &&
            !rejected.take(output,outputStamp),"mismatched actual body or eye projection reaches its exact camera guard and fails whole publication");
    }
    NativeImpostorRegistry emptyRegistry; const auto emptyTicket=baseline::ticket(emptyRegistry);
    ImpostorGenerationCapture emptyPost;
    check(emptyPost.arm(baseline::frame,baseline::backend)&&
        emptyPost.begin(emptyTicket.identity,emptyTicket.cookie,emptyTicket.stamp,baseline::extent,{},&original),
        "current deferred-only viewer source begins with the same owned actual camera contract");
    (void)deferred(emptyPost,emptyTicket,original);
    check(emptyPost.beginPass(ImpostorGenerationCapturePass::Post0,nullptr,true)&&emptyPost.endPass(0)&&
        emptyPost.beginPass(ImpostorGenerationCapturePass::Post1,nullptr,true)&&emptyPost.endPass(0),
        "both current viewer post phases are explicitly witnessed empty without fabricated lighting packets or eye draws");
    auto emptyCensus=baseline::census(false);
    emptyCensus.postDeferredEyeDraws=emptyCensus.postDeferredRepeatEyeDraws=0;
    check(emptyPost.finish(emptyTicket.identity,emptyTicket.cookie,emptyCensus)&&emptyPost.take(result,stamp)&&
        result.valid()&&result.depthCamera.enabled&&result.depthCamera.projection==original.projection&&
        result.depthCamera.view==original.view&&!result.hasAvatarPost,
        "complete current deferred-only source preserves exact camera metadata while publishing no redundant post-eye packets");
    NativeImpostorRegistry planarRegistry; const auto selected=baseline::ticket(planarRegistry); ImpostorGenerationCapture planar;
    check(planar.arm(baseline::frame,baseline::backend) &&
        planar.begin(selected.identity,selected.cookie,selected.stamp,baseline::extent),"old planar collector overload remains source-compatible");
    baseline::allPasses(planar,selected,false);
    check(planar.finish(selected.identity,selected.cookie,baseline::census(false)) && planar.take(result,stamp) &&
        result.valid() && !result.depthCamera.enabled,"null camera pointer preserves old planar source contract");
}
}
int main()
{
    try {
        impostor_depth_capture_test::metadata(); impostor_depth_capture_test::animatedBoundsAnchor();
        impostor_depth_capture_test::collector();
        std::cout<<"[PASS] Impostor depth metadata capture CPU="<<impostor_depth_capture_test::checks
            <<" sourceCamera=owned mainMvp=proved bodyProjection=every-draw coordinateOrigin=double"
            <<" GLImages=0 devices=0 GLContexts=0 waits=0\n";
        return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL "<<error.what()<<std::endl; return 1; }
}
