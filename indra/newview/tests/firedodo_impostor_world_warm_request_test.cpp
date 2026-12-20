// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_impostor_world_warm_request.h"
#include <iostream>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace world_warm_request_test
{
using namespace firedodo_native;
static unsigned checks=0,sourceCalls=0,readyEvents=0,pendingSourceCalls=0;
constexpr Id firstFrame=100,backend=7;
constexpr std::uintptr_t cookie=1234;
constexpr std::uint64_t startTime=5000;
const ImpostorIdentity ticket{11,12,13,backend};
static void check(bool value,const char* label) { ++checks; if(!value) throw std::runtime_error(label); }
static bool reason(const ImpostorWorldWarmRequest& owner,const char* value) { return std::string(owner.diagnostic())==value; }
static void failed(const ImpostorWorldWarmRequest& owner,const char* value) {
    check(!owner.active()&&!owner.needsSource()&&!owner.activeRenderFrame(firstFrame,cookie)&&reason(owner,value),
        "failure revokes source and final retry permissions with an exact named reason");
}
static void prepared(ImpostorWorldWarmRequest& owner) {
    check(owner.arm(firstFrame,backend,cookie,startTime),"cold request arm succeeds");
    check(owner.claimSource(firstFrame,startTime+1),"one cold source claim succeeds");
    check(owner.submitted(firstFrame,cookie,ticket,true),"complete source submission enters exact asynchronous wait");
}
static void cold()
{
    ImpostorWorldWarmRequest owner;
    check(!owner.active()&&!owner.needsSource()&&!owner.preserveDepth()&&
        !owner.depthRenderFrame(firstFrame,cookie,ticket)&&owner.poll(firstFrame,backend,cookie,{},false,startTime)==ImpostorWorldWarmPoll::Inactive,
        "fresh owner has no speculative work or final retry");
    check(owner.arm(firstFrame,backend,cookie,startTime)&&owner.needsSource()&&!owner.identity().valid()&&!owner.preserveDepth(),
        "cold absence of initial registry ticket is permitted and existing requests remain planar by default");
    check(owner.poll(firstFrame+1,backend,cookie,{},false,startTime+1)==ImpostorWorldWarmPoll::Waiting&&owner.needsSource(),"waiting before source claim does not invent a registry ticket");
    sourceCalls+=owner.claimSource(firstFrame+1,startTime+2);
    check(sourceCalls==1&&!owner.needsSource()&&owner.sourceFrame()==firstFrame+1,"exactly one generation is authorized by one claim");
    sourceCalls+=owner.claimSource(firstFrame+1,startTime+3);
    check(sourceCalls==1&&owner.poll(firstFrame+1,backend,cookie,{},false,startTime+3)==ImpostorWorldWarmPoll::Waiting,
        "repeated claim cannot regenerate while the same-frame source outcome is pending");
    check(owner.submitted(firstFrame+1,cookie,ticket,true)&&sameImpostorIdentity(owner.identity(),ticket),"post-generation exact registry identity is retained");
    for(Id offset=2;offset<5;++offset) {
        sourceCalls+=owner.claimSource(firstFrame+offset,startTime+offset+3);
        check(owner.poll(firstFrame+offset,backend,cookie,ticket,false,startTime+offset+3)==ImpostorWorldWarmPoll::Waiting,
            "authoritative native source remains pending without producer waits or another generation");
    }
    check(sourceCalls==1,"pending native retirement cannot trigger a second source");
    const auto ready=owner.poll(firstFrame+5,backend,cookie,ticket,true,startTime+9); readyEvents+=ready==ImpostorWorldWarmPoll::Ready;
    check(readyEvents==1&&owner.readyFrame()==firstFrame+5&&owner.activeRenderFrame(firstFrame+5,cookie)&&
        !owner.depthRenderFrame(firstFrame+5,cookie,ticket),"exact retired planar image authorizes one final scene retry without granting depth routing");
    check(!owner.activeRenderFrame(firstFrame+6,cookie)&&!owner.activeRenderFrame(firstFrame+5,cookie+1),"final retry requires exact ready frame and avatar incarnation");
    const auto repeated=owner.poll(firstFrame+5,backend,cookie,ticket,true,startTime+10); readyEvents+=repeated==ImpostorWorldWarmPoll::Ready;
    check(repeated==ImpostorWorldWarmPoll::Waiting&&readyEvents==1&&!owner.claimSource(firstFrame+5,startTime+10),"same-frame polling never emits another retry or source permission");
    check(owner.consumed()&&!owner.consumed()&&!owner.active()&&owner.readyFrame()==0,"final retry consumes exactly once and revokes route");
    check(owner.poll(0,0,0,{},false,0)==ImpostorWorldWarmPoll::Inactive,"consumed requests stay inactive rather than retrying");
    check(owner.arm(firstFrame+20,backend,cookie,startTime+30)&&owner.needsSource()&&!owner.identity().valid()&&owner.sourceFrame()==0,
        "a separate explicit request resets previously consumed metadata");
    owner.cancel("named-user-cancel"); failed(owner,"named-user-cancel");
}
static void adopted()
{
    ImpostorWorldWarmRequest owner;
    check(owner.arm(firstFrame,backend,cookie,startTime,ticket,firstFrame-2)&&!owner.needsSource()&&owner.sourceFrame()==firstFrame-2&&!owner.preserveDepth(),
        "authoritative existing pending generation is adopted without cold regeneration");
    for(Id offset=0;offset<4;++offset) {
        pendingSourceCalls+=owner.claimSource(firstFrame+offset,startTime+offset);
        check(owner.poll(firstFrame+offset,backend,cookie,ticket,false,startTime+offset)==ImpostorWorldWarmPoll::Waiting,
            "adopted pending generation remains exact and nonregenerative");
    }
    check(pendingSourceCalls==0&&owner.poll(firstFrame+4,backend,cookie,ticket,true,startTime+4)==ImpostorWorldWarmPoll::Ready,
        "adopted producer may retire and authorize the single retry without any source claim");
    check(!owner.arm(firstFrame+4,backend,cookie+1,startTime+4)&&reason(owner,"world-warm-request-already-active")&&
        owner.activeRenderFrame(firstFrame+4,cookie)&&sameImpostorIdentity(owner.identity(),ticket),"rearm cannot replace a live final retry or its exact ticket");
    check(owner.consumed(),"adopted pending producer consumes normally");
    check(owner.arm(firstFrame,backend,cookie,startTime,ticket,firstFrame),"same-frame authoritative pending generation is valid");
    check(!owner.submitted(firstFrame,cookie,ticket,true),"adopted pending producer cannot accept an invented new source outcome");
    failed(owner,"world-warm-unexpected-source-outcome");
}
static void invalidArms()
{
    for(unsigned mode=0;mode<10;++mode) {
        ImpostorWorldWarmRequest owner; auto pending=ticket; Id source=firstFrame-1,frame=firstFrame,epoch=backend;
        std::uintptr_t lifetime=cookie; std::uint64_t now=startTime;
        switch(mode) {
        case 0: frame=0; break;
        case 1: epoch=invalidCompletion; break;
        case 2: lifetime=0; break;
        case 3: now=0; break;
        case 4: source=firstFrame+1; break;
        case 5: source=0; break;
        case 6: pending={}; break;
        case 7: ++pending.backend; break;
        case 8: pending.resource=0; break;
        default: source=invalidCompletion; break;
        }
        check(!owner.arm(frame,epoch,lifetime,now,pending,source),"malformed arm or partial/foreign/future pending provenance rejects");
        failed(owner,mode<4?"world-warm-invalid-arm":"world-warm-invalid-pending-source");
    }
}
static void mismatches()
{
    for(unsigned mode=0;mode<7;++mode) {
        ImpostorWorldWarmRequest owner; prepared(owner); auto current=ticket; Id epoch=backend; auto lifetime=cookie;
        if(mode==0) ++epoch;
        else if(mode==1) ++lifetime;
        else if(mode==2) ++current.avatar;
        else if(mode==3) ++current.resource;
        else if(mode==4) ++current.generation;
        else if(mode==5) ++current.backend;
        else current={};
        check(owner.poll(firstFrame+1,epoch,lifetime,current,true,startTime+2)==ImpostorWorldWarmPoll::Failed,
            "ready image never certifies changed backend, lifetime or exact post-submission registry ticket");
        failed(owner,mode==0?"world-warm-backend-changed":(mode==1?"world-warm-avatar-lifetime-changed":"world-warm-current-ticket-changed"));
    }
    for(unsigned mode=0;mode<5;++mode) {
        ImpostorWorldWarmRequest owner; check(owner.arm(firstFrame,backend,cookie,startTime)&&owner.claimSource(firstFrame,startTime+1),"source outcome mismatch fixture claims once");
        auto current=ticket; Id frame=firstFrame; auto lifetime=cookie; bool success=true;
        if(mode==0) ++frame; else if(mode==1) ++lifetime; else if(mode==2) success=false; else if(mode==3) current={}; else ++current.backend;
        check(!owner.submitted(frame,lifetime,current,success),"incomplete or foreign source outcome cannot enter native wait");
        failed(owner,mode<2?"world-warm-source-frame-or-lifetime-changed":(mode==2?"world-warm-source-not-complete-or-submitted":"world-warm-source-ticket-invalid"));
    }
    ImpostorWorldWarmRequest absent; check(absent.arm(firstFrame,backend,cookie,startTime)&&absent.claimSource(firstFrame,startTime+1),"missing outcome fixture armed");
    check(absent.poll(firstFrame+1,backend,cookie,{},false,startTime+2)==ImpostorWorldWarmPoll::Failed,"source outcome cannot silently be lost across frames"); failed(absent,"world-warm-source-outcome-missing");
    check(absent.arm(firstFrame+2,backend,cookie,startTime+3)&&absent.needsSource(),"separate explicit request retries after a named failure");
}
static void budgetsAndRetry()
{
    for(unsigned mode=0;mode<5;++mode) {
        ImpostorWorldWarmRequest owner; prepared(owner); Id frame=firstFrame+1; std::uint64_t now=startTime+2;
        if(mode==0) frame=firstFrame-1;
        else if(mode==1) frame=firstFrame+ImpostorWorldWarmRequest::maxFrames;
        else if(mode==2) now=0;
        else if(mode==3) now=startTime-1;
        else now=startTime+ImpostorWorldWarmRequest::maxMilliseconds;
        check(owner.poll(frame,backend,cookie,ticket,false,now)==ImpostorWorldWarmPoll::Failed,"invalid observations and exact budget boundaries terminate bounded work");
        const char* causes[]={"world-warm-frame-regressed-or-invalid","world-warm-frame-budget-exhausted","world-warm-clock-unavailable","world-warm-clock-regressed","world-warm-time-budget-exhausted"}; failed(owner,causes[mode]);
    }
    ImpostorWorldWarmRequest edge; prepared(edge);
    check(edge.poll(firstFrame+119,backend,cookie,ticket,false,startTime+9999)==ImpostorWorldWarmPoll::Waiting,"last allowed frame and millisecond remain usable");
    check(edge.poll(firstFrame+119,backend,cookie,ticket,false,startTime+9998)==ImpostorWorldWarmPoll::Failed,"clock monotonicity is checked after initial arm too"); failed(edge,"world-warm-clock-regressed");
    ImpostorWorldWarmRequest missing; prepared(missing);
    check(missing.poll(firstFrame+1,backend,cookie,ticket,true,startTime+2)==ImpostorWorldWarmPoll::Ready,"one final retry fixture is ready");
    check(missing.poll(firstFrame+2,backend,cookie,ticket,true,startTime+3)==ImpostorWorldWarmPoll::Failed,"unconsumed final retry never migrates into a second frame"); failed(missing,"world-warm-render-frame-unconsumed");
    ImpostorWorldWarmRequest revoked; prepared(revoked);
    check(revoked.poll(firstFrame+1,backend,cookie,ticket,true,startTime+2)==ImpostorWorldWarmPoll::Ready,"ready-lease revocation fixture is ready");
    check(revoked.poll(firstFrame+1,backend,cookie,ticket,false,startTime+3)==ImpostorWorldWarmPoll::Failed,"ready route cannot outlive authoritative image availability"); failed(revoked,"world-warm-ready-image-unavailable");
    ImpostorWorldWarmRequest claim; check(claim.arm(firstFrame,backend,cookie,startTime)&&!claim.claimSource(firstFrame,0),"source claim requires authoritative monotonic clock"); failed(claim,"world-warm-clock-unavailable");
}
static void depth()
{
    ImpostorWorldWarmRequest owner;
    check(owner.arm(firstFrame,backend,cookie,startTime,{},0,true)&&owner.preserveDepth()&&owner.needsSource()&&
        owner.sourceFrame()==0&&!owner.identity().valid()&&!owner.depthRenderFrame(firstFrame,cookie,ticket),
        "depth mode freezes one fresh-source request without an adopted image or premature main override");
    check(owner.poll(firstFrame+1,backend,cookie,{},false,startTime+1)==ImpostorWorldWarmPoll::Waiting&&owner.needsSource(),
        "a depth target still awaits one actual ordinary source rather than inventing a source generation");
    unsigned claims=owner.claimSource(firstFrame+1,startTime+2)?1u:0u;
    claims+=owner.claimSource(firstFrame+1,startTime+3)?1u:0u;
    check(claims==1&&owner.sourceFrame()==firstFrame+1&&owner.preserveDepth()&&
        owner.submitted(firstFrame+1,cookie,ticket,true),"fresh depth capture authorizes and accepts exactly one complete same-frame source");
    for(Id offset=2;offset<5;++offset) {
        claims+=owner.claimSource(firstFrame+offset,startTime+offset+3)?1u:0u;
        check(owner.poll(firstFrame+offset,backend,cookie,ticket,false,startTime+offset+3)==ImpostorWorldWarmPoll::Waiting&&
            !owner.depthRenderFrame(firstFrame+offset,cookie,ticket),
            "pending depth producers neither grant routing nor permit extra source generation");
    }
    check(claims==1&&owner.poll(firstFrame+5,backend,cookie,ticket,true,startTime+9)==ImpostorWorldWarmPoll::Ready&&
        owner.activeRenderFrame(firstFrame+5,cookie)&&owner.depthRenderFrame(firstFrame+5,cookie,ticket),
        "only the retired exact fresh source grants one depth main retry");
    check(!owner.depthRenderFrame(firstFrame+4,cookie,ticket)&&!owner.depthRenderFrame(firstFrame+6,cookie,ticket)&&
        !owner.depthRenderFrame(firstFrame+5,0,ticket)&&!owner.depthRenderFrame(firstFrame+5,cookie+1,ticket),
        "depth routing requires the exact ready frame and target incarnation");
    for(unsigned field=0;field<5;++field) {
        auto different=ticket;
        if(field==0) ++different.avatar; else if(field==1) ++different.resource;
        else if(field==2) ++different.generation; else if(field==3) ++different.backend; else different={};
        check(!owner.depthRenderFrame(firstFrame+5,cookie,different),
            "a foreign avatar resource generation backend or invalid identity never receives the depth override");
    }
    check(!owner.arm(firstFrame+5,backend,cookie,startTime+10)&&owner.preserveDepth()&&
        owner.depthRenderFrame(firstFrame+5,cookie,ticket),
        "rearming an active depth owner cannot replace its immutable mode or exact retry identity");
    check(owner.poll(firstFrame+5,backend,cookie,ticket,true,startTime+11)==ImpostorWorldWarmPoll::Waiting&&
        !owner.claimSource(firstFrame+5,startTime+11),"repeat polling does not emit a second depth retry or source claim");
    check(owner.consumed()&&!owner.consumed()&&!owner.depthRenderFrame(firstFrame+5,cookie,ticket)&&
        owner.poll(0,0,0,{},false,0)==ImpostorWorldWarmPoll::Inactive,
        "consumption revokes the depth route exactly once");
    check(owner.arm(firstFrame+10,backend,cookie,startTime+20)&&!owner.preserveDepth()&&
        !owner.depthRenderFrame(firstFrame+5,cookie,ticket)&&owner.needsSource(),
        "a new default request after depth consumption resets to the existing planar behavior");
    for(unsigned field=0;field<6;++field) {
        ImpostorWorldWarmRequest rejected; ImpostorIdentity pending; Id source=0;
        if(field==0) { pending=ticket; source=firstFrame-1; }
        else if(field==1) pending.avatar=ticket.avatar;
        else if(field==2) pending.resource=ticket.resource;
        else if(field==3) pending.generation=ticket.generation;
        else if(field==4) pending.backend=ticket.backend;
        else source=firstFrame-1;
        check(!rejected.arm(firstFrame,backend,cookie,startTime,pending,source,true)&&!rejected.preserveDepth()&&
            !rejected.depthRenderFrame(firstFrame,cookie,ticket),
            "depth mode refuses every complete or partial pending producer instead of adopting planar provenance");
        failed(rejected,"world-depth-requires-fresh-source");
    }
    for(unsigned mode=0;mode<9;++mode) {
        ImpostorWorldWarmRequest rejected;
        check(rejected.arm(firstFrame,backend,cookie,startTime,{},0,true)&&rejected.claimSource(firstFrame,startTime+1)&&
            rejected.submitted(firstFrame,cookie,ticket,true),"depth revocation fixture owns one fresh source");
        auto current=ticket; auto lifetime=cookie; Id currentBackend=backend,frame=firstFrame+1;
        auto now=startTime+2;
        if(mode==0) ++current.avatar; else if(mode==1) ++current.resource;
        else if(mode==2) ++current.generation; else if(mode==3) ++current.backend;
        else if(mode==4) ++lifetime; else if(mode==5) ++currentBackend;
        else if(mode==6) frame=firstFrame+ImpostorWorldWarmRequest::maxFrames;
        else if(mode==7) now=startTime+ImpostorWorldWarmRequest::maxMilliseconds;
        else current={};
        check(rejected.poll(frame,currentBackend,lifetime,current,true,now)==ImpostorWorldWarmPoll::Failed&&
            !rejected.active()&&!rejected.depthRenderFrame(frame,cookie,ticket)&&!rejected.claimSource(frame,now),
            "target source identity lifetime backend deadlines and missing ticket revoke all depth source/retry authority");
    }
    ImpostorWorldWarmRequest unconsumed;
    check(unconsumed.arm(firstFrame,backend,cookie,startTime,{},0,true)&&unconsumed.claimSource(firstFrame,startTime+1)&&
        unconsumed.submitted(firstFrame,cookie,ticket,true)&&
        unconsumed.poll(firstFrame+1,backend,cookie,ticket,true,startTime+2)==ImpostorWorldWarmPoll::Ready,
        "one depth final retry is ready before missed-consumption control");
    check(unconsumed.poll(firstFrame+2,backend,cookie,ticket,true,startTime+3)==ImpostorWorldWarmPoll::Failed&&
        !unconsumed.depthRenderFrame(firstFrame+1,cookie,ticket),"depth retry cannot move to another frame or survive a missed terminal consumption");
    failed(unconsumed,"world-warm-render-frame-unconsumed");
    ImpostorWorldWarmRequest revoked;
    check(revoked.arm(firstFrame,backend,cookie,startTime,{},0,true)&&revoked.claimSource(firstFrame,startTime+1)&&
        revoked.submitted(firstFrame,cookie,ticket,true)&&
        revoked.poll(firstFrame+1,backend,cookie,ticket,true,startTime+2)==ImpostorWorldWarmPoll::Ready,
        "depth lease-loss control begins with one exact retired image");
    check(revoked.poll(firstFrame+1,backend,cookie,ticket,false,startTime+3)==ImpostorWorldWarmPoll::Failed&&
        !revoked.depthRenderFrame(firstFrame+1,cookie,ticket),
        "authoritative image revocation removes a same-frame depth override immediately");
    failed(revoked,"world-warm-ready-image-unavailable");
    ImpostorWorldWarmRequest cancelled;
    check(cancelled.arm(firstFrame,backend,cookie,startTime,{},0,true)&&cancelled.claimSource(firstFrame,startTime+1)&&
        cancelled.submitted(firstFrame,cookie,ticket,true)&&
        cancelled.poll(firstFrame+1,backend,cookie,ticket,true,startTime+2)==ImpostorWorldWarmPoll::Ready,
        "explicit cancellation control has a real exact depth retry");
    cancelled.cancel("world-depth-target-policy-changed");
    check(!cancelled.depthRenderFrame(firstFrame+1,cookie,ticket),"policy cancellation immediately revokes the depth override");
    failed(cancelled,"world-depth-target-policy-changed");
}
}
int main()
{
    using namespace world_warm_request_test;
    static_assert(!std::is_copy_constructible<ImpostorWorldWarmRequest>::value,"one coordinator cannot duplicate source/retry authority");
    cold(); adopted(); invalidArms(); mismatches(); budgetsAndRetry(); depth();
    std::cout<<"[PASS] Impostor world warm request CPU="<<checks<<" coldSourceCalls="<<sourceCalls<<" pendingSourceCalls="<<pendingSourceCalls
        <<" readyEvents="<<readyEvents<<" maxSources=1 maxFinalRetries=1 nativeDevices=0 GLContexts=0"<<std::endl;
    return 0;
}
