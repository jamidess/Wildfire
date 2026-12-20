// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define FIREDODO_NATIVE_PROBE_UPDATE_TEST
#include "../firedodo_native_probe_refresh.h"
#include "../firedodo_native_probe_local_schedule.h"
#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace firedodo_native
{
// Synthetic policy artifacts only. This executable creates no GPU resource,
// completed native lease, GL camera invocation, or live scene publication.
class ReflectionProbeUpdateTestAccess
{
public:
    static ReflectionProbeNativeArtifact make(ReflectionProbeArtifactInfo info)
    {return ReflectionProbeNativeArtifact(info,std::make_shared<int>(7));}
};
}
namespace refresh_test
{
using namespace firedodo_native;
using Check=NativeProbeSourceRefreshCheck;
using Stage=ReflectionProbeUpdateStage;
using UpdateCheck=ReflectionProbeUpdateCheck;
using Phase=ReflectionProbeSourcePhase;
using Kind=ReflectionProbeArtifactKind;
unsigned checks=0;
void need(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
ProbeSourceIdentity source(unsigned row){return {1,1000+row,2,3,static_cast<std::int32_t>(row)};}
NativeProbeSourceRefreshRequest request()
{NativeProbeSourceRefreshRequest value;value.source=source(1);value.resolution=64;value.probeLevel=3;value.sourceExtent={256,256};return value;}
void guards()
{
    const auto original=request();
    const auto decision=[&](const NativeProbeSourceRefreshRequest& value,const ProbeSourceIdentity& actual,
        bool active=false,bool due=false,bool cube=true,bool paused=false,bool relevant=true,
        unsigned resolution=64,Extent extent={256,256},unsigned level=3) {
        return nativeProbeSourceRefreshPriority(value,actual,active,due,cube,paused,relevant,resolution,extent,level);};
    need(original.valid() && decision(original,original.source)==Check::Ready,"exact local request can prefer its next complete stock cycle");
    need(decision({},original.source)==Check::NoRequest,"absent request leaves ordinary stock scheduling unchanged");
    need(decision(original,original.source,true)==Check::ActiveStockCycle,"an active twelve-face cycle cannot be interrupted");
    need(decision(original,original.source,false,true)==Check::DefaultPriority,"periodic default due retains stock priority");
    for(unsigned field=0;field<5;++field)
    {
        auto stale=original.source;
        switch(field){case 0:++stale.managerEpoch;break;case 1:++stale.sourceSerial;break;
        case 2:++stale.propertyRevision;break;case 3:++stale.slotRevision;break;case 4:++stale.cubeIndex;break;}
        need(decision(original,stale)==Check::StaleSource,"all five exact source identity words reject stale aliases");
    }
    need(decision(original,{})==Check::StaleSource,"missing actual source cannot be relabelled to a requested identity");
    need(decision(original,original.source,false,false,false)==Check::InactiveSource,"inactive cube slot cannot request a capture");
    need(decision(original,original.source,false,false,true,true)==Check::Paused,"paused local probes do not get native overrides");
    need(decision(original,original.source,false,false,true,false,false)==Check::Irrelevant,"irrelevant local probes do not get native overrides");
    auto global=original;global.source=source(0);
    need(decision(global,global.source,false,false,true,true,false)==Check::Ready,"default source remains exempt from local pause/relevance rules");
    need(decision(global,global.source,false,true,true,true,false)==Check::DefaultPriority,"due default remains ordinary priority even when itself requested");
    for(unsigned level:{0u,1u,2u,4u})need(decision(original,original.source,false,false,true,false,true,64,{256,256},level)==Check::ProfileMismatch,
        "old actual linked probe levels cannot reuse a different requested profile");
    for(unsigned resolution:{0u,32u,128u})need(decision(original,original.source,false,false,true,false,true,resolution)==Check::NonCanonicalExtent,
        "actual source resolution must equal the requested canonical profile");
    for(Extent extent:{Extent{0,256},Extent{256,0},Extent{128,256},Extent{256,512}})
        need(decision(original,original.source,false,false,true,false,true,64,extent)==Check::NonCanonicalExtent,
            "both actual source dimensions must match canonical four-times-resolution extent");
    for(unsigned resolution:{64u,128u,256u,512u})for(unsigned level:{1u,2u,3u})
    {auto value=original;value.resolution=resolution;value.sourceExtent={resolution*4,resolution*4};value.probeLevel=level;
        need(value.valid()&&decision(value,value.source,false,false,true,false,true,resolution,value.sourceExtent,level)==Check::Ready,
            "all original stock detailed profiles remain admissible");}
    for(unsigned phase=0;phase<2;++phase)for(unsigned face=0;face<6;++face)
    {auto value=original;value.phase=phase?Phase::Bounce:Phase::Direct;value.face=face;
        need(decision(value,value.source)==Check::Ready,"wanted phase and face are diagnostics and cannot steer the stock cursor");}
    for(unsigned mutation=0;mutation<5;++mutation)
    {auto value=original;switch(mutation){case 0:value.face=6;break;case 1:value.phase=static_cast<Phase>(99);break;
        case 2:value.sourceExtent.width=128;break;case 3:value.resolution=32;break;case 4:value.probeLevel=0;break;}
        need(!value.valid()&&decision(value,value.source)==Check::NoRequest,"malformed requests fail closed before candidate scheduling");}
    need(std::string(nativeProbeSourceRefreshReason(Check::ProfileMismatch))=="profile-mismatch"&&
        std::string(nativeProbeSourceRefreshReason(Check::ActiveStockCycle))=="active-stock-cycle","stable diagnostic reasons name actual policy decisions");
    for(bool previous:{false,true})for(bool present:{false,true})for(bool same:{false,true})
        need(nativeProbeSourceRefreshPrefer(previous,present,same)==(!present||same||!previous),
            "production fairness preserves a normal local cycle after a real different-source override");
    need(nativeProbeSourceRefreshPrefer(true,false,false)&&nativeProbeSourceRefreshPrefer(true,true,true)&&
        !nativeProbeSourceRefreshPrefer(true,true,false),"absent normal candidate and already-requested candidate do not invent a conflicting override");
}
void throttle()
{
    NativeLocalProbeSchedule schedule;const auto target=source(1),peer=source(2);
    need(schedule.retain(target)&&schedule.retain(peer)&&schedule.selected(target),"actual native scheduler freezes two exact local participants");
    schedule.action(10.);
    need(!schedule.captureAllowed(target,100,10.249,0,0)&&schedule.captureAllowed(target,100,10.25,0,0),
        "retired clear can still miss an actual face before the quarter-second throttle expires");
    need(!schedule.captureAllowed(target,100,20.,0,1),"elapsed time cannot retire an explicitly held native owner");
    need(schedule.captureAllowed(target,100,20.,0,0),"the same exact source becomes admissible only after observed retirement");
    need(!schedule.captureAllowed(target,100,20.,1,0)&&!schedule.captureAllowed(target,100,20.,0,2),
        "one queued face and every native flight prevent a second source capture");
    need(NativeLocalProbeSchedule::sourceWorkAllowed(1,0)&&!NativeLocalProbeSchedule::sourceWorkAllowed(2,0)&&
        !NativeLocalProbeSchedule::sourceWorkAllowed(0,1),"source work drains one packet but never submits alongside another flight");
    schedule.captured(100,20.);
    need(!schedule.captureAllowed(target,100,21.,0,0)&&schedule.captureAllowed(target,101,20.25,0,0),
        "revisits do not bypass once-per-frame or quarter-second source admission");
    need(!schedule.completedCycle(peer)&&schedule.selected(target)&&schedule.completedCycle(target)&&schedule.selected(peer),
        "only real completion of the selected native cycle rotates retained sources");
}
void defaultPriorityAndRejectionBackoff()
{
    NativeLocalProbeSchedule schedule;
    const ProbeSourceIdentity local225{1,225,2,3,1};
    const ProbeSourceIdentity local227{1,227,2,3,2};
    const ProbeSourceIdentity local228{1,228,2,3,3};
    const ProbeSourceIdentity default0{1,100,2,3,0};
    // Live startup sequence: local probes register before same-level default cube=0.
    need(schedule.retain(local225)&&schedule.retain(local227)&&schedule.retain(local228),"three local sources register before default");
    need(schedule.selected(local225),"first registered local source initially holds selection");
    need(schedule.retainDefault(default0)&&schedule.selected(local225),"retainDefault preserves active turn unless caller requests default priority");
    need(schedule.preferDefault()&&schedule.selected(default0),"preferDefault immediately selects unpublished default cube=0 when idle");
    need(schedule.completedCycle(default0)&&schedule.selected(local225),"completing default cube=0 rotates cleanly to first local source");

    // Repeated CAPTURE_REJECTED on local225 must apply bounded backoff (0.5s -> 2s -> 5s -> 15s)
    // and rotate selection to healthy neighbors instead of livelocking every 0.25s.
    need(schedule.rejectedAttempt(local225,1000,10.0,true)&&schedule.rejectedCount()==1,"first rejection records telemetry and rotates");
    const auto* r225=schedule.rejectionState(local225);
    need(r225&&r225->consecutive==1&&r225->lastFrame==1000&&r225->cooldownUntil==10.5,"first rejection imposes 0.5s cooldown");
    need(schedule.selected(local227),"rejection rotates selection immediately to healthy neighbor local227");
    need(!schedule.cooldownExpired(local225,10.49)&&schedule.cooldownExpired(local225,10.5),"cooldown boundary is exact at 0.5s");

    // Healthy neighbors complete while local225 is still cooling down; scheduler skips cooled-down slot.
    need(schedule.completedCycle(local227)&&schedule.selected(local228),"local227 completes and advances to local228");
    need(schedule.completedCycle(local228)&&schedule.selected(default0),"local228 completes and wraps to default0");
    need(schedule.completedCycle(default0)&&schedule.selected(local225),"default0 completes and wraps to local225");
    need(!schedule.captureAllowed(local225,1010,10.3,0,0),"captureAllowed blocks cooled-down source even after quarter-second throttle");
    need(schedule.advanceFromCooledDown(10.3)&&schedule.selected(local227),"advanceFromCooledDown skips cooled-down local225 to ready neighbor");

    // Verify full bounded exponential backoff progression: 0.5s -> 2.0s -> 5.0s -> 15.0s -> 15.0s.
    need(schedule.rejectedAttempt(local225,1020,20.0,false)&&schedule.selected(local227),"non-rotating rejection preserves current selected peer");
    need(r225->consecutive==2&&r225->cooldownUntil==22.0,"second consecutive rejection imposes 2.0s cooldown");
    need(schedule.rejectedAttempt(local225,1030,25.0,false)&&r225->consecutive==3&&r225->cooldownUntil==30.0,"third consecutive rejection imposes 5.0s cooldown");
    need(schedule.rejectedAttempt(local225,1040,35.0,false)&&r225->consecutive==4&&r225->cooldownUntil==50.0,"fourth consecutive rejection imposes 15.0s cooldown");
    need(schedule.rejectedAttempt(local225,1050,60.0,false)&&r225->consecutive==5&&r225->cooldownUntil==75.0&&schedule.rejectedCount()==5,
        "subsequent rejections clamp at 15.0s maximum cooldown");

    // When all retained sources are simultaneously in cooldown, advanceFromCooledDown fails closed.
    need(schedule.rejectedAttempt(local227,1051,60.0,true)&&schedule.rejectedAttempt(local228,1052,60.0,true)&&
        schedule.rejectedAttempt(default0,1053,60.0,true),"all sources enter cooldown");
    need(!schedule.advanceFromCooledDown(60.1)&&!schedule.captureAllowed(*schedule.next(),1054,60.4,0,0),
        "all-cooled-down bank refuses capture until earliest backoff expires");
    need(schedule.advanceFromCooledDown(60.5)&&schedule.captureAllowed(*schedule.next(),1055,60.5,0,0),
        "earliest 0.5s peer unblocks as soon as its cooldown expires");

    // Successful completion clears rejection state and backoff.
    schedule.clearRejection(local225);
    need(r225->consecutive==0&&r225->cooldownUntil<0.&&schedule.cooldownExpired(local225,0.0),
        "clearRejection resets consecutive failure count and cooldown");
    need(schedule.rejectedAttempt(default0,1060,80.0,false)&&!schedule.cooldownExpired(default0,80.2),"default source also tracks rejection cooldown");
    need(schedule.preferDefault()&&schedule.completedCycle(default0)&&schedule.cooldownExpired(default0,80.2),
        "completedCycle automatically clears prior rejection state");

    // Incomplete-source prioritization (preferWhere): when default0 is in cooldown and local225/local227 are already
    // Complete, preferWhere selects incomplete local228 instead of re-running Complete local225!
    need(schedule.selected(local225),"after default0 completes, cursor sits on local225");
    need(schedule.rejectedAttempt(default0,1070,90.0,false)&&!schedule.cooldownExpired(default0,90.1),"default0 enters cooldown at t=90.0");
    need(schedule.preferWhere(90.1,[&](const ProbeSourceIdentity& candidate){
        return candidate==default0 || candidate==local228;
    }) && schedule.selected(local228),
        "preferWhere skips cooled-down default0 and already-Complete local225/local227 to select incomplete local228");
}
struct Trace
{
    unsigned initialDirect0Consumed=0,accepted=0,missedHeld=0,missedThrottle=0,sourceCycles=0,ordinaryCycles=0,defaultCycles=0;
    unsigned queuedPeak=0,flightPeak=0,completedFrame=0;
    bool stockOrder=true,nativeOrder=true,activeCycleStable=true;
};
Trace cadence(bool prioritize)
{
    // Minimal stock cursor model, not a clone or execution of the GL manager:
    // 256 ordinary rows, one real twelve-face Direct/Bounce cycle per row.
    // Only the newly extracted production preference decides a cycle override.
    const auto target=source(1);NativeLocalProbeSchedule schedule;need(schedule.retain(target),"cadence retains its requested exact source");
    auto refresh=request();ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;config.shadows=false;
    config.sourceDomain=ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;
    ReflectionProbeUpdatePolicy policy;const ReflectionProbeUpdateIdentity producer{11,12,13,14,15,16};
    Id resource=100,fence=1;bool created=false,bootstrapped=false,queued=false,flight=false,previousOverride=false;
    enum class Job{Clear,Face,Irradiance,Radiance};Job job=Job::Clear;unsigned retireAt=0;
    ReflectionProbeFaceObservation queuedObservation;
    Trace trace;unsigned ordinaryRow=1,stockRow=1,stockFace=12,lastDefault=0;Id previousCycleSerial=0;
    const auto artifact=[&](Kind kind,unsigned index=0) {
        ReflectionProbeArtifactInfo info;info.identity=producer;info.kind=kind;info.resource=++resource;
        info.generation=kind==Kind::ClearedRadiance?0:1;info.face=index%6;info.phase=index<6?Phase::Direct:Phase::Bounce;
        info.extent=kind==Kind::SourceHdrFace?config.sourceExtent():kind==Kind::Irradiance?Extent{16,16}:Extent{64,64};
        info.mipLevels=kind==Kind::SourceHdrFace||kind==Kind::Irradiance?1:config.radianceMipLevels();
        return ReflectionProbeUpdateTestAccess::make(info);
    };
    for(unsigned frame=1;frame<=3600;++frame)
    {
        const double now=static_cast<double>(frame)/60.;
        if(flight&&frame>=retireAt)
        {
            flight=false;
            if(job==Job::Clear)
            {need(policy.installBootstrap(artifact(Kind::ClearedRadiance),fence,fence)==UpdateCheck::Ready&&
                policy.begin(1,1)==UpdateCheck::Ready,"explicit synthetic clear retirement opens the portable face policy");bootstrapped=true;}
            else need(policy.advance(fence)==UpdateCheck::Ready,"portable policy observes the supplied mock fence retirement");
            if(job==Job::Radiance)
            {need(policy.publish(fence)==UpdateCheck::Ready&&policy.published()&&schedule.completedCycle(target),
                "all twelve policy faces plus both retired mock filters complete before native schedule rotation");trace.completedFrame=frame;break;}
        }
        if(bootstrapped&&!flight)
        {
            if(queued)
            {const auto index=trace.accepted;trace.nativeOrder=trace.nativeOrder&&queuedObservation.phase==(index<6?Phase::Direct:Phase::Bounce)&&queuedObservation.face==index%6;
                need(policy.acceptFace(queuedObservation,artifact(Kind::SourceHdrFace,index),++fence)==UpdateCheck::Ready,
                    "actual portable policy accepts only the captured wanted phase and face in order");
                ++trace.accepted;queued=false;flight=true;job=Job::Face;retireAt=frame+7;}
            else if(policy.stage()==Stage::AwaitIrradiance)
            {need(policy.attachIrradiance(artifact(Kind::Irradiance),++fence)==UpdateCheck::Ready,"six accepted direct faces precede the mock IR job");
                flight=true;job=Job::Irradiance;retireAt=frame+19;}
            else if(policy.stage()==Stage::AwaitRadiance)
            {need(policy.attachRadiance(artifact(Kind::Radiance),++fence)==UpdateCheck::Ready,"six accepted bounce faces precede the mock RAD job");
                flight=true;job=Job::Radiance;retireAt=frame+7;}
        }
        trace.queuedPeak=(std::max)(trace.queuedPeak,queued?1u:0u);trace.flightPeak=(std::max)(trace.flightPeak,flight?1u:0u);
        if(stockFace==12)
        {
            const bool due=frame-lastDefault>=120;unsigned normal=ordinaryRow;
            ordinaryRow=ordinaryRow==255?1:ordinaryRow+1;
            stockRow=due?0:normal;
            refresh.phase=policy.stage()==Stage::BounceFaces?Phase::Bounce:Phase::Direct;
            refresh.face=static_cast<std::uint32_t>(policy.faceCount()%6);
            const auto decision=nativeProbeSourceRefreshPriority(refresh,target,false,due,true,false,true,64,{256,256},3);
            if(!due&&prioritize&&decision==Check::Ready&&
                nativeProbeSourceRefreshPrefer(previousOverride,true,normal==1))
            {stockRow=1;previousOverride=normal!=1;}
            else if(!due)previousOverride=false;
            if(due){lastDefault=frame;++trace.defaultCycles;}
            else if(stockRow==1)++trace.sourceCycles;else ++trace.ordinaryCycles;
            stockFace=0;previousCycleSerial=source(stockRow).sourceSerial;
        }
        const auto actual=source(stockRow);const auto index=stockFace++;
        trace.stockOrder=trace.stockOrder&&index<12;
        trace.activeCycleStable=trace.activeCycleStable&&actual.sourceSerial==previousCycleSerial&&
            nativeProbeSourceRefreshPriority(refresh,target,true,false,true,false,true,64,{256,256},3)==Check::ActiveStockCycle;
        if(stockRow!=1)continue;
        if(!created&&index==0)
        {need(policy.reset(producer,config)==UpdateCheck::Ready&&policy.begin(1,1)==UpdateCheck::NotReady,
            "first observed Direct0 creates the source policy and cannot fabricate a captured face or native bootstrap");
            created=true;flight=true;job=Job::Clear;retireAt=frame+25;schedule.action(now);++trace.initialDirect0Consumed;continue;}
        if(!bootstrapped||(policy.stage()!=Stage::DirectFaces&&policy.stage()!=Stage::BounceFaces))continue;
        const auto wanted=policy.faceCount();
        if(index!=wanted)continue;
        if(flight){++trace.missedHeld;continue;}
        if(!schedule.captureAllowed(target,frame,now,queued?1u:0u,flight?1u:0u)){++trace.missedThrottle;continue;}
        ReflectionProbeFaceObservation observation;observation.frame=frame;observation.camera=5000+frame;
        observation.phase=index<6?Phase::Direct:Phase::Bounce;observation.face=index%6;observation.extent=config.sourceExtent();
        observation.origin={{1,2,3}};observation.view={{1,0,0,0,0,1,0,0,0,0,1,0,-1,-2,-3,1}};
        observation.projection={{1,0,0,0,0,1,0,0,0,0,-1.0004f,-1,0,0,-.20004f,0}};
        observation.nearClip=.1f;observation.farClip=512;observation.profile=reflectionProbeSourceProfile(config,observation.phase);
        need(policy.canAcceptFace(observation)==UpdateCheck::Ready,"stock invocation passes the actual portable wanted-face preflight");
        queuedObservation=observation;queued=true;schedule.captured(frame,now);trace.queuedPeak=(std::max)(trace.queuedPeak,1u);
    }
    return trace;
}
}
int main()
{
    try
    {
        using namespace refresh_test;guards();throttle();defaultPriorityAndRejectionBackoff();
        const auto passive=cadence(false),priority=cadence(true);
        need(passive.initialDirect0Consumed==1&&priority.initialDirect0Consumed==1,
            "both cadence controls reproduce the initial actual Direct0 consumed by producer initialization");
        need(!passive.completedFrame&&passive.accepted<12,"passive 256-row hook does not finish within the finite sixty-second stock cadence");
        need(priority.completedFrame>0&&priority.completedFrame<1800&&priority.accepted==12,
            "production cycle priority finishes all twelve wanted policy faces within the same finite cadence");
        need(priority.missedHeld>0,"wanted source persists across a held mock clear instead of abandoning the cycle");
        need(priority.defaultCycles>0&&priority.ordinaryCycles>0&&priority.sourceCycles>1,
            "periodic defaults and normal local cycles retain service alongside repeated requested source cycles");
        need(priority.stockOrder&&priority.nativeOrder&&priority.activeCycleStable&&passive.activeCycleStable,
            "every stock cycle remains complete and every accepted native phase/face stays ordered");
        need(priority.queuedPeak==1&&priority.flightPeak==1&&passive.queuedPeak<=1&&passive.flightPeak<=1,
            "cadence never grows beyond one queued capture and one observed native job");
        std::cout<<"PASS native probe refresh CPU="<<checks<<" passiveFaces="<<passive.accepted
            <<" priorityFaces="<<priority.accepted<<" completedFrame="<<priority.completedFrame
            <<" normalCycles="<<priority.ordinaryCycles<<" defaultCycles="<<priority.defaultCycles
            <<" queuedPeak="<<priority.queuedPeak<<" nativeFlightPeak="<<priority.flightPeak
            <<" GPUExecuted=0 GLContexts=0 realGLManagerExecuted=0 syntheticPolicyArtifacts=1\n";return 0;
    }
    catch(const std::exception& error){std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
}
