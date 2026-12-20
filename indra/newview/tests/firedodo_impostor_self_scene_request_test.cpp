// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_impostor_self_scene_request.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace impostor_self_scene_request_test
{
using namespace firedodo_native;
static unsigned checks=0,readyEvents=0;
static constexpr Id startFrame=100,backend=7;
static constexpr std::uintptr_t cookie=1234;
static constexpr std::uint64_t startTime=5000;
static const ImpostorIdentity ticket{11,12,13,backend};

static void check(bool condition,const char* label) {
    ++checks; if(!condition) throw std::runtime_error(label);
}
static bool reason(const ImpostorSelfSceneRequest& request,const char* value) {
    return std::string(request.diagnostic())==value;
}
static void prepared(ImpostorSelfSceneRequest& request,bool timed=false,
    ImpostorSelfSceneRequestLimits limits={}) {
    check(request.arm(startFrame,backend,cookie,timed?startTime:0,limits),"request arm succeeds");
    check(request.wantsSource(startFrame,timed?startTime:0),"the explicit request claims one source attempt");
    check(request.submitted(startFrame,cookie,ticket,true),"complete native source enters async wait");
}
static void failed(const ImpostorSelfSceneRequest& request,const char* value) {
    check(!request.active()&&!request.waiting()&&!request.activeRenderFrame(startFrame,cookie)&&
        !request.activeRenderFrame(startFrame+1,cookie)&&reason(request,value),
        "failure revokes any route override and reports the exact cause");
}

static void basicLifecycle()
{
    static_assert(!std::is_copy_constructible<ImpostorSelfSceneRequest>::value,"copying must not duplicate once scheduling");
    static_assert(!std::is_move_constructible<ImpostorSelfSceneRequest>::value,"the viewer keeps one stable request owner");
    static_assert(noexcept(std::declval<ImpostorSelfSceneRequest&>().cancel()),"optional request cancellation must not unwind the viewer");
    ImpostorSelfSceneRequest request;
    check(!request.active()&&!request.waiting()&&!request.sourceRequested()&&!request.identity().valid()&&
        request.sourceFrame()==0&&request.readyFrame()==0&&reason(request,""),"empty request owns no source or route");
    check(request.poll(startFrame,backend,cookie,{},false)==ImpostorSelfScenePoll::Inactive&&
        !request.consumed()&&!request.wantsSource(startFrame)&&!request.submitted(startFrame,cookie,ticket,true),
        "idle polling and callbacks cannot fabricate an active request");
    check(request.arm(startFrame,backend,cookie),"first bounded request arms");
    check(request.active()&&request.waiting()&&request.backend()==backend&&request.lifetimeCookie()==cookie&&
        !request.sourceRequested()&&!request.activeRenderFrame(startFrame,cookie),"arming does not publish or activate an atlas");
    check(request.poll(startFrame,backend,cookie,{},true)==ImpostorSelfScenePoll::Waiting&&
        !request.activeRenderFrame(startFrame,cookie),"an arbitrary ready hint before a submitted source never schedules the preview");
    check(request.wantsSource(startFrame)&&request.sourceRequested()&&request.sourceFrame()==startFrame,
        "source claim records its own generation frame");
    check(!request.wantsSource(startFrame)&&!request.wantsSource(startFrame+1),
        "repeated polling cannot authorize another generation that revokes its pending ticket");
    check(request.poll(startFrame,backend,cookie,{},false)==ImpostorSelfScenePoll::Waiting,
        "same-frame synchronous source observation can finish after a harmless pre-submit poll");
    check(request.submitted(startFrame,cookie,ticket,true)&&sameImpostorIdentity(request.identity(),ticket)&&
        request.waiting()&&!request.activeRenderFrame(startFrame,cookie),"native submit proof pins every identity dimension");
    for(Id frame=startFrame;frame<startFrame+5;++frame) {
        check(request.poll(frame,backend,cookie,ticket,false)==ImpostorSelfScenePoll::Waiting&&
            !request.wantsSource(frame)&&!request.activeRenderFrame(frame,cookie),
            "cache producer waits nonblocking without a second source attempt or main route override");
    }
    check(request.poll(startFrame+5,backend,cookie,ticket,true)==ImpostorSelfScenePoll::Ready,
        "only authoritative cache retirement schedules the later main-view frame");
    ++readyEvents;
    check(request.activeRenderFrame(startFrame+5,cookie)&&!request.activeRenderFrame(startFrame,cookie)&&
        !request.activeRenderFrame(startFrame+6,cookie)&&!request.activeRenderFrame(startFrame+5,cookie+1)&&
        request.sourceFrame()==startFrame&&request.readyFrame()==startFrame+5,
        "source and main frames are distinct while route validity is exact in main frame and lifetime");
    check(request.poll(startFrame+5,backend,cookie,ticket,true)==ImpostorSelfScenePoll::Waiting&&
        request.activeRenderFrame(startFrame+5,cookie),"same-frame repeated polls do not emit a second Ready event");
    check(request.consumed()&&!request.consumed()&&!request.active()&&!request.waiting()&&
        !request.activeRenderFrame(startFrame+5,cookie)&&reason(request,""),"the main override is consumed exactly once");
    check(request.poll(startFrame+6,backend,cookie,ticket,true)==ImpostorSelfScenePoll::Inactive&&
        !request.wantsSource(startFrame+6),"consumed requests cannot rearm from later ready cache hints");
    check(request.arm(startFrame+7,backend,cookie)&&!request.sourceRequested()&&!request.identity().valid()&&
        request.readyFrame()==0&&request.sourceFrame()==0,"a new explicit command clears previous source and route proof");
    request.cancel(); failed(request,"self-scene-request-cancelled");
    check(request.poll(startFrame+8,backend,cookie,ticket,true)==ImpostorSelfScenePoll::Failed&&
        !request.submitted(startFrame+8,cookie,ticket,true),"cancelled requests retain their failure without publishing later hints");
}

static void sourceAdmission()
{
    for(unsigned field=0;field<6;++field) {
        ImpostorSelfSceneRequest request;
        const bool armed=request.arm(field==0?0:field==1?invalidCompletion:startFrame,
            field==2?0:field==3?invalidCompletion:backend,field==4?0:cookie,0,
            field==5?ImpostorSelfSceneRequestLimits{0,10000}:ImpostorSelfSceneRequestLimits{});
        check(!armed,"zero/sentinel frames, backends, cookies and zero frame budget reject arming");
        failed(request,"self-scene-invalid-arm");
    }
    for(const auto limits:{ImpostorSelfSceneRequestLimits{invalidCompletion,10000},ImpostorSelfSceneRequestLimits{120,0}}) {
        ImpostorSelfSceneRequest request;
        check(!request.arm(startFrame,backend,cookie,0,limits),"sentinel frame and zero elapsed budgets reject");
        failed(request,"self-scene-invalid-arm");
    }
    {
        ImpostorSelfSceneRequest request;
        check(request.arm(startFrame,backend,cookie)&&!request.submitted(startFrame,cookie,ticket,true),
            "source completion without the single source claim rejects");
        failed(request,"self-scene-unexpected-source-outcome");
    }
    for(unsigned scenario=0;scenario<5;++scenario) {
        ImpostorSelfSceneRequest request;
        check(request.arm(startFrame,backend,cookie)&&request.wantsSource(startFrame),"malformed source fixture requests one attempt");
        auto value=ticket;
        if(scenario==3) value.generation=0;
        if(scenario==4) ++value.backend;
        const bool accepted=request.submitted(scenario==0?startFrame+1:startFrame,
            scenario==1?cookie+1:cookie,value,scenario!=2);
        check(!accepted,"wrong source frame/lifetime, incomplete source and malformed/backend tickets reject");
        failed(request,scenario<=1?"self-scene-source-frame-or-lifetime-changed":
            scenario==2?"self-scene-source-not-complete-or-submitted":"self-scene-source-ticket-invalid");
        check(!request.identity().valid()&&!request.wantsSource(startFrame+1),
            "failed source does not retain a ticket or authorize another attempt");
    }
    {
        ImpostorSelfSceneRequest request; prepared(request);
        check(!request.submitted(startFrame,cookie,ticket,true),"duplicate source outcomes reject rather than resubmit or replace");
        failed(request,"self-scene-unexpected-source-outcome");
    }
    {
        ImpostorSelfSceneRequest request;
        check(request.arm(startFrame,backend,cookie)&&request.wantsSource(startFrame)&&
            request.poll(startFrame+1,backend,cookie,ticket,true)==ImpostorSelfScenePoll::Failed,
            "a claimed generation without a same-frame outcome does not wait indefinitely");
        failed(request,"self-scene-source-outcome-missing");
    }
    {
        ImpostorSelfSceneRequest request; prepared(request);
        check(!request.arm(startFrame+1,backend+1,cookie+1)&&request.active()&&request.waiting()&&
            sameImpostorIdentity(request.identity(),ticket)&&request.sourceFrame()==startFrame,
            "nested explicit commands cannot overwrite an active source lifetime or backend");
        check(reason(request,"self-scene-request-already-active"),"nested refusal is observable");
        check(request.poll(startFrame+1,backend,cookie,ticket,true)==ImpostorSelfScenePoll::Ready&&reason(request,""),
            "a nested arm refusal does not poison the original request or its eventual publication");
        ++readyEvents;
    }
}

static void exactIdentityAndLifetime()
{
    for(unsigned field=0;field<6;++field) {
        ImpostorSelfSceneRequest request; prepared(request);
        auto current=ticket;
        if(field==0) ++current.avatar;
        if(field==1) ++current.resource;
        if(field==2) ++current.generation;
        if(field==3) ++current.backend;
        if(field==4) current={};
        if(field==5) current.generation=invalidCompletion;
        check(request.poll(startFrame+1,backend,cookie,current,true)==ImpostorSelfScenePoll::Failed,
            "a ready hint cannot override a changed or malformed exact current ticket");
        failed(request,"self-scene-current-ticket-changed");
    }
    for(unsigned field=0;field<4;++field) {
        ImpostorSelfSceneRequest request; prepared(request);
        check(request.poll(startFrame+1,field==0?backend+1:field==1?0:backend,
            field==2?cookie+1:field==3?0:cookie,ticket,false)==ImpostorSelfScenePoll::Failed,
            "backend teardown and avatar replacement abort even while the native image is still pending");
        failed(request,field<=1?"self-scene-backend-changed":"self-scene-avatar-lifetime-changed");
    }
    for(unsigned phase=0;phase<2;++phase) {
        ImpostorSelfSceneRequest request;
        check(request.arm(startFrame,backend,cookie),"pre-submit lifetime proof fixture arms");
        if(phase) check(request.wantsSource(startFrame),"pre-submit source was requested");
        check(request.poll(startFrame,backend,cookie+1,{},false)==ImpostorSelfScenePoll::Failed,
            "lifetime replacement before any submit is also fail closed");
        failed(request,"self-scene-avatar-lifetime-changed");
    }
    for(unsigned scenario=0;scenario<4;++scenario) {
        ImpostorSelfSceneRequest request; prepared(request);
        check(request.poll(startFrame+1,backend,cookie,ticket,true)==ImpostorSelfScenePoll::Ready,
            "ready-frame invalidation fixture first gets a real scheduling event");
        ++readyEvents;
        auto current=ticket; if(scenario==2) ++current.generation;
        const auto status=request.poll(scenario==0?startFrame+2:startFrame+1,backend,
            scenario==3?cookie+1:cookie,current,scenario!=1);
        check(status==ImpostorSelfScenePoll::Failed,"ready override cannot escape its frame, image or identity proof");
        failed(request,scenario==0?"self-scene-render-frame-unconsumed":scenario==1?"self-scene-ready-image-unavailable":
            scenario==2?"self-scene-current-ticket-changed":"self-scene-avatar-lifetime-changed");
    }
}

static void boundedObservation()
{
    {
        ImpostorSelfSceneRequest request; prepared(request,false,{3,10000});
        check(request.poll(startFrame+2,backend,cookie,ticket,false)==ImpostorSelfScenePoll::Waiting,
            "last allowed waiting frame remains nonblocking");
        check(request.poll(startFrame+3,backend,cookie,ticket,true)==ImpostorSelfScenePoll::Failed,
            "an image arriving at the frame deadline cannot resurrect the request");
        failed(request,"self-scene-frame-budget-exhausted");
    }
    {
        ImpostorSelfSceneRequest request;
        check(request.arm(startFrame,backend,cookie,0,{2,10000})&&!request.wantsSource(startFrame+2),
            "a source claim at the deadline cannot extend the request");
        failed(request,"self-scene-frame-budget-exhausted");
    }
    {
        ImpostorSelfSceneRequest request; prepared(request);
        check(request.poll(startFrame+2,backend,cookie,ticket,false)==ImpostorSelfScenePoll::Waiting&&
            request.poll(startFrame+1,backend,cookie,ticket,true)==ImpostorSelfScenePoll::Failed,
            "frame regression relative to the latest observation rejects");
        failed(request,"self-scene-frame-regressed-or-invalid");
    }
    for(Id badFrame:{Id(0),startFrame-1,invalidCompletion}) {
        ImpostorSelfSceneRequest request;
        check(request.arm(startFrame,backend,cookie)&&!request.wantsSource(badFrame),
            "invalid or regressed source frame rejects before the one source attempt");
        failed(request,"self-scene-frame-regressed-or-invalid");
    }
    {
        ImpostorSelfSceneRequest request; prepared(request,true,{120,10});
        check(request.poll(startFrame+1,backend,cookie,ticket,false,startTime+9)==ImpostorSelfScenePoll::Waiting,
            "a timed request can wait within both independent bounds");
        check(request.poll(startFrame+1,backend,cookie,ticket,true,startTime+10)==ImpostorSelfScenePoll::Failed,
            "the millisecond deadline also expires without frame advancement");
        failed(request,"self-scene-time-budget-exhausted");
    }
    {
        ImpostorSelfSceneRequest request;
        check(request.arm(startFrame,backend,cookie,startTime,{120,10})&&!request.wantsSource(startFrame,startTime+10),
            "time exhausted before source generation cannot start GPU work");
        failed(request,"self-scene-time-budget-exhausted");
    }
    for(unsigned scenario=0;scenario<3;++scenario) {
        ImpostorSelfSceneRequest request; prepared(request,true);
        if(scenario==2) check(request.poll(startFrame+1,backend,cookie,ticket,false,startTime+5)==ImpostorSelfScenePoll::Waiting,
            "clock-regression fixture observes a later monotonic time");
        check(request.poll(startFrame+1,backend,cookie,ticket,true,
            scenario==0?0:scenario==1?startTime-1:startTime+4)==ImpostorSelfScenePoll::Failed,
            "enabled elapsed budget requires a nonzero monotonic clock throughout waiting");
        failed(request,scenario==0?"self-scene-clock-unavailable":"self-scene-clock-regressed");
    }
    {
        ImpostorSelfSceneRequest request; prepared(request);
        check(request.poll(startFrame+1,backend,cookie,ticket,true,startTime+1000000)==ImpostorSelfScenePoll::Ready,
            "frame-only clients explicitly ignore optional elapsed hints");
        ++readyEvents;
    }
    {
        ImpostorSelfSceneRequest request;
        const Id highFrame=invalidCompletion-4;
        const std::uint64_t highTime=(std::numeric_limits<std::uint64_t>::max)()-4;
        check(request.arm(highFrame,backend,cookie,highTime,{3,3})&&request.wantsSource(highFrame,highTime)&&
            request.submitted(highFrame,cookie,ticket,true),"high counters are admitted without deadline-addition overflow");
        check(request.poll(highFrame+2,backend,cookie,ticket,false,highTime+2)==ImpostorSelfScenePoll::Waiting&&
            request.poll(highFrame+2,backend,cookie,ticket,true,highTime+3)==ImpostorSelfScenePoll::Failed,
            "elapsed subtraction detects the high-counter deadline without wrapping");
        failed(request,"self-scene-time-budget-exhausted");
    }
    {
        ImpostorSelfSceneRequest request; prepared(request);
        char custom[]="caller-source-view-changed"; request.cancel(custom); custom[0]='X';
        failed(request,"caller-source-view-changed");
        request.cancel("later-must-not-hide-first-failure");
        failed(request,"caller-source-view-changed");
        check(request.arm(startFrame+1,backend,cookie)&&request.active()&&!request.sourceRequested()&&reason(request,""),
            "a later explicit retry starts clean after the first attempt's terminal diagnostic");
    }
}
}

int main()
{
    try {
        using namespace impostor_self_scene_request_test;
        basicLifecycle(); sourceAdmission(); exactIdentityAndLifetime(); boundedObservation();
        std::cout<<"[PASS] Native impostor self-scene request CPU="<<checks<<" readyEvents="<<readyEvents
            <<" devices=0 GLContexts=0 maxSourceAttempts=1 boundedFrameAndElapsed=1"
            <<" exactTicketLifetimeBackend=1 oneFrameRouteOverride=1 nonblockingSchedule=1 GPUExecutionClaim=0"<<std::endl;
        return 0;
    }
    catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<std::endl; return 1; }
}
