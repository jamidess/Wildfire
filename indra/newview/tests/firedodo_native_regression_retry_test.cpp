// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_regression_retry.h"

#include <iostream>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace
{
using namespace firedodo_native;
unsigned checks=0;
constexpr std::uint64_t frame=100,time=1000;
void check(bool value,const char* message) { ++checks; if(!value) throw std::runtime_error(message); }
NativeRegressionEvent event(const NativeRegressionCommand& command,NativeRegressionStage stage)
{
    NativeRegressionEvent value; value.token=command.token; value.stage=stage; value.avatarCookie=1234;
    value.identity={11,12,30+command.token.caseNumber,7}; value.sourceFrame=command.frame;
    value.mainFrame=stage==NativeRegressionStage::Source?0:command.frame+1;
    value.metadata.rootCount=1; value.metadata.meshRoots=1; value.metadata.rootFaces={{2,0}};
    value.metadata.geometry={1,110,198,1,110,198}; value.complete=true; value.nativeDepthReady=true;
    value.physical=stage==NativeRegressionStage::Source?8:stage==NativeRegressionStage::Main?1:0; value.owned=value.physical;
    if(stage==NativeRegressionStage::Main || stage==NativeRegressionStage::Final) {
        value.impostorDraws=1; value.depthDraws=command.kind==NativeRegressionCase::SelfDepth?1:0;
    }
    if(stage==NativeRegressionStage::Final) {
        value.excludedRoots=1; value.excludedDraws=1; value.excludedFaces=2; value.excludedRootFaces={{2,0}};
        value.excludedRootDraws={{1,0}}; value.exclusionComplete=true;
    }
    return value;
}
NativeRegressionSnapshot fixture()
{
    NativeRegressionSuite suite; NativeRegressionExpected expected;
    expected.avatarCookie=1234; expected.backend=7; expected.rootCount=1; expected.meshRoots=1; expected.rootFaces={{2,0}};
    if(!suite.arm(1,frame,time,expected)) throw std::runtime_error("authored retry fixture arm");
    NativeRegressionCommand command,unused;
    if(!suite.poll(frame,time,command) || !suite.observe(event(command,NativeRegressionStage::Source))) throw std::runtime_error("fixture source");
    (void)suite.poll(frame+1,time+1,unused);
    for(auto stage:{NativeRegressionStage::Ready,NativeRegressionStage::Main,NativeRegressionStage::Final})
        if(!suite.observe(event(command,stage))) throw std::runtime_error("fixture planar chain");
    if(!suite.poll(frame+4,time+4,command) || !suite.observe(event(command,NativeRegressionStage::Source))) throw std::runtime_error("fixture depth source");
    (void)suite.poll(frame+5,time+5,unused);
    if(!suite.observe(event(command,NativeRegressionStage::Ready))) throw std::runtime_error("fixture depth ready");
    auto rejected=event(command,NativeRegressionStage::Main); rejected.complete=false; rejected.nativeDepthReady=false;
    rejected.owned=0; rejected.unsupported=1; rejected.impostorDraws=rejected.depthDraws=0;
    setNativeRegressionEventDiagnostic(rejected,"impostor-depth-coordinate-origin-or-anchor-changed");
    if(suite.observe(rejected) || suite.active()) throw std::runtime_error("fixture must preserve a terminal rejected Main");
    return suite.snapshot();
}
bool eligible(const NativeRegressionSnapshot& value)
{ return nativeRegressionRetryEligible(value,true,false,1,frame,time,frame+5,time+5); }
template<class Change> void rejects(const NativeRegressionSnapshot& original,Change change,const char* label)
{ auto changed=original; change(changed); check(!eligible(changed),label); }
void historyInheritance()
{
    static_assert(noexcept(std::declval<NativeRegressionSuite&>().inheritStoppedRetryHistory(std::declval<const NativeRegressionSuite&>())),
        "stopped history inheritance cannot throw");
    const auto expected=fixture().expected;
    const auto stop=[&](NativeRegressionSuite& suite,bool source) {
        NativeRegressionCommand command;
        if(!suite.arm(1,frame,time,expected)||!suite.poll(frame,time,command)) throw std::runtime_error("history fixture arm");
        if(source&&!suite.observe(event(command,NativeRegressionStage::Source))) throw std::runtime_error("history fixture source");
        (void)suite.fail(command.token,"authored-stopped-history");
    };
    NativeRegressionSuite idle,emptyPrior;
    check(!idle.inheritStoppedRetryHistory(emptyPrior),"an idle prior has no stopped retry history");
    NativeRegressionSuite pending; NativeRegressionCommand command,unused;
    check(pending.arm(1,frame,time,expected)&&pending.poll(frame,time,command),"pending prior setup");
    check(!idle.inheritStoppedRetryHistory(pending),"an active prior cannot transfer history");
    check(pending.observe(event(command,NativeRegressionStage::Source)),"active prior has a real generation");
    check(!idle.inheritStoppedRetryHistory(pending),"an active prior remains ineligible even after source ownership");
    NativeRegressionSuite beforeSource; stop(beforeSource,false);
    check(!idle.inheritStoppedRetryHistory(beforeSource),"a first attempt stopped before Source has no generation to inherit");
    NativeRegressionSuite prior; stop(prior,true); const auto before=prior.snapshot();
    check(idle.inheritStoppedRetryHistory(prior),"only fresh Idle destination inherits a stopped failed source history");
    const auto inherited=idle.snapshot(); const auto after=prior.snapshot();
    check(!idle.active()&&inherited.run==0&&inherited.result==NativeRegressionResult::Pending&&inherited.activeCase==0&&
        inherited.cases[0].observedStages==0&&inherited.cases[1].observedStages==0&&inherited.cases[0].commandsIssued==0&&
        inherited.cases[0].identity==NativeRegressionIdentity{}&&!inherited.cases[0].hasRejectedEvent&&inherited.diagnostic[0]==0,
        "history transfer copies no snapshot, accepted stages, case budget or terminal diagnostic");
    check(after.run==before.run&&after.result==before.result&&after.diagnostic==before.diagnostic&&
        after.cases[0].identity==before.cases[0].identity&&after.cases[0].observedStages==before.cases[0].observedStages&&
        after.cases[0].sourceFrame==before.cases[0].sourceFrame&&after.cases[0].evidence[0].identity==before.cases[0].evidence[0].identity&&
        after.cases[0].diagnostic==before.cases[0].diagnostic&&!prior.active(),"prior failed snapshot and accepted source evidence remain unchanged");
    check(!idle.inheritStoppedRetryHistory(prior),"even an Idle destination cannot inherit a second time once its history is populated");
    check(!idle.arm(1,frame+1,time+1,expected),"inherited run number cannot be reused");
    check(!idle.arm(2,frame-1,time+1,expected),"inherited monotonic frame cannot regress");
    check(!idle.arm(2,frame+1,time-1,expected),"inherited monotonic time cannot regress");
    check(idle.arm(2,frame+1,time+1,expected)&&idle.poll(frame+1,time+1,command),"a fresh higher run starts at a new Source command");
    auto source=event(command,NativeRegressionStage::Source);
    check(!idle.observe(source)&&!idle.active(),"a new runtime cannot recycle the inherited source generation");
    NativeRegressionSuite next;
    check(next.inheritStoppedRetryHistory(prior)&&next.arm(2,frame+1,time+1,expected)&&next.poll(frame+1,time+1,command),"independent fresh destination can start a whole retry");
    source=event(command,NativeRegressionStage::Source); ++source.identity.generation;
    check(next.observe(source)&&next.snapshot().cases[0].observedStages==1&&
        next.snapshot().cases[0].identity==source.identity&&next.snapshot().cases[1].observedStages==0,
        "complete genuinely newer Source is admitted without importing prior accepted evidence");
    (void)next.poll(frame+2,time+2,unused);
    for(auto stage:{NativeRegressionStage::Ready,NativeRegressionStage::Main,NativeRegressionStage::Final}) {
        auto value=event(command,stage); value.identity=source.identity;
        check(next.observe(value),"new generation establishes its own Ready Main Final chain");
    }
    check(next.poll(frame+5,time+5,command),"fresh retry independently issues depth after settlement");
    source=event(command,NativeRegressionStage::Source); ++source.identity.generation;
    check(next.observe(source),"fresh depth source generation is newer again");
    (void)next.poll(frame+6,time+6,unused);
    for(auto stage:{NativeRegressionStage::Ready,NativeRegressionStage::Main,NativeRegressionStage::Final}) {
        auto value=event(command,stage); value.identity=source.identity;
        check(next.observe(value),"new retry depth has its own exact accepted chain");
    }
    check(!next.active()&&next.snapshot().result==NativeRegressionResult::Success,
        "complete fresh retry may succeed only through both new four-stage chains");
    NativeRegressionSuite successTarget;
    check(!successTarget.inheritStoppedRetryHistory(next),"successful source history cannot become a stopped failed retry");
    check(!prior.inheritStoppedRetryHistory(beforeSource),"previously armed stopped destination cannot import history");
    NativeRegressionSuite activeTarget;
    check(activeTarget.arm(4,frame+10,time+10,expected)&&!activeTarget.inheritStoppedRetryHistory(prior),"active target cannot overwrite its current run");
    check(!prior.inheritStoppedRetryHistory(prior),"self-history transfer cannot mutate a stopped report");
}
void policy()
{
    static_assert(noexcept(nativeRegressionRetryEligible(NativeRegressionSnapshot{},true,false,1,1,1,1,1)),"retry policy cannot throw");
    static_assert(std::is_trivially_copyable<NativeRegressionSnapshot>::value,"retry inputs own bounded pointer-free evidence");
    const auto original=fixture();
    check(eligible(original),"exact preserved transient Main invalidation authorizes one fresh whole-suite attempt");
    check(original.cases[0].observedStages==4&&original.cases[1].observedStages==2&&original.cases[1].hasRejectedEvent,
        "eligibility never adds accepted evidence or erases rejection");
    check(!nativeRegressionRetryEligible(original,false,false,1,frame,time,frame+5,time+5),"planar source numerical failure cannot retry");
    check(!nativeRegressionRetryEligible(original,true,true,1,frame,time,frame+5,time+5),"report failure cannot retry");
    for(unsigned attempt:{0u,2u,3u,100u})
        check(!nativeRegressionRetryEligible(original,true,false,attempt,frame,time,frame+5,time+5),"only first of at most two attempts may retry");
    check(nativeRegressionRetryMaxAttempts==2&&nativeRegressionRetryMaxFrames==1200&&nativeRegressionRetryMaxMilliseconds==240000,
        "fixed overall attempt/frame/time ceilings are explicit");
    check(nativeRegressionRetryWithinBudget(frame,time,frame+1199,time+239999),"shared event admission predicate admits the last in-budget tick");
    check(!nativeRegressionRetryWithinBudget(frame,time,frame+1199,time+240001),"a later final event cannot reuse an earlier239999tick admission after the total time budget expires");
    check(!nativeRegressionRetryWithinBudget(frame,time,frame+1200,time+1),"shared event admission rejects exact frame1200 boundary");
    check(!nativeRegressionRetryWithinBudget(frame,time,frame+1,time+240000),"shared event admission rejects exact240000ms boundary");
    for(unsigned field=0;field<4;++field) for(const auto invalid:{std::uint64_t(0),(std::numeric_limits<std::uint64_t>::max)()}) {
        std::array<std::uint64_t,4> input{{frame,time,frame+1,time+1}}; input[field]=invalid;
        check(!nativeRegressionRetryWithinBudget(input[0],input[1],input[2],input[3]),"shared budget rejects missing/max-sentinel original or current observations");
    }
    check(!nativeRegressionRetryWithinBudget(frame,time,frame-1,time+1)&&!nativeRegressionRetryWithinBudget(frame,time,frame+1,time-1),
        "shared budget never subtracts regressed unsigned observations");
    const auto nearMaximum=(std::numeric_limits<std::uint64_t>::max)()-10;
    check(nativeRegressionRetryWithinBudget(nearMaximum,nearMaximum,nearMaximum+1,nearMaximum+1),"valid near-sentinel observations use differences without addition overflow");
    check(nativeRegressionRetryEligible(original,true,false,1,frame,time,frame+1199,time+239999),"last frame and millisecond inside whole-run budget remain eligible");
    for(const auto frames:{frame-1,frame+4,frame+1200,frame+1201,(std::numeric_limits<std::uint64_t>::max)()})
        check(!nativeRegressionRetryEligible(original,true,false,1,frame,time,frames,time+5),"regressed, before-Main or exhausted frame budget cannot retry");
    for(const auto now:{std::uint64_t(0),time-1,time+240000,time+240001,(std::numeric_limits<std::uint64_t>::max)()})
        check(!nativeRegressionRetryEligible(original,true,false,1,frame,time,frame+5,now),"missing, regressed or exhausted monotonic time cannot retry");
    check(!nativeRegressionRetryEligible(original,true,false,1,0,time,frame+5,time+5)&&
        !nativeRegressionRetryEligible(original,true,false,1,frame,0,frame+5,time+5),"original-start observations cannot be missing");
    check(!nativeRegressionRetryEligible(original,true,false,1,frame+1,time,frame+5,time+5),"budget cannot be reset after the first command");
    rejects(original,[](auto& s){s.result=NativeRegressionResult::Success;},"successful suites do not retry");
    rejects(original,[](auto& s){s.result=NativeRegressionResult::Pending;},"active/pending suites do not retry");
    rejects(original,[](auto& s){s.activeCase=0;},"only second depth case may retry");
    rejects(original,[](auto& s){s.visual=static_cast<NativeRegressionVisualStatus>(9);},"visual acceptance cannot enter retry evidence");
    rejects(original,[](auto& s){++s.run;},"foreign run cannot match preserved case tokens");
    rejects(original,[](auto& s){s.expected.avatarCookie=0;},"invalid original expectations cannot retry");
    rejects(original,[](auto& s){s.cases[0].result=NativeRegressionResult::Failed;},"failed planar case cannot be replaced");
    rejects(original,[](auto& s){s.cases[0].observedStages=3;},"incomplete planar chain cannot retry");
    rejects(original,[](auto& s){s.cases[1].observedStages=3;},"rejected Main cannot be counted as successful evidence");
    rejects(original,[](auto& s){s.cases[1].hasRejectedEvent=false;},"missing exact rejected evidence cannot retry");
    rejects(original,[](auto& s){s.cases[0].commandsIssued=2;},"duplicate planar command cannot retry");
    rejects(original,[](auto& s){s.cases[1].commandsIssued=2;},"duplicate depth command cannot retry");
    rejects(original,[](auto& s){s.cases[1].kind=NativeRegressionCase::SelfPlanar;},"planar-only rejection is not eligible");
    rejects(original,[](auto& s){s.cases[1].evidence[2]=s.cases[1].rejectedEvent;},"rejected evidence cannot also occupy an accepted slot");
    rejects(original,[](auto& s){s.cases[0].hasRejectedEvent=true;},"earlier rejection cannot disappear into planar success");
    rejects(original,[](auto& s){s.cases[0].evidence[3].excludedFaces=1;},"strict existing final exclusion proof remains mandatory");
    rejects(original,[](auto& s){++s.cases[1].evidence[1].mainFrame;},"Ready and rejected Main must own one exact frame");
    rejects(original,[](auto& s){++s.cases[1].evidence[0].identity.generation;},"source and ready identities cannot be mixed");
    rejects(original,[](auto& s){++s.cases[1].metadata.geometry.vertices;},"case and event geometry cannot differ");
    rejects(original,[](auto& s){s.cases[1].evidence[0].nativeDepthReady=false;},"source D24 availability remains required");
    rejects(original,[](auto& s){s.cases[1].evidence[1].nativeDepthReady=false;},"ready D24 availability remains required");
    rejects(original,[](auto& s){s.cases[1].evidence[0].owned=7;},"source ownership census cannot be weakened");
    rejects(original,[](auto& s){s.cases[1].rejectedEvent.excludedRoots=1;},"failed Main cannot claim successful final exclusions");
    rejects(original,[](auto& s){s.cases[1].rejectedEvent.excludedRootDraws[1]=1;},"failed Main cannot hide a routed attachment contributor");
    for(unsigned slot=0;slot<7;++slot) for(unsigned risk=0;risk<6;++risk) {
        auto changed=original;
        auto& e=slot<4?changed.cases[0].evidence[slot]:slot<6?changed.cases[1].evidence[slot-4]:changed.cases[1].rejectedEvent;
        if(risk==0)e.glAtlasUploads=1; else if(risk==1)e.glDepthUploads=1; else if(risk==2)e.sceneImageImports=1;
        else if(risk==3)e.atlasProducerWaits=1; else if(risk==4)e.hybridBackground=true; else e.directAvatarDraws=1;
        check(!eligible(changed),"any accepted or rejected rendered import/wait/hybrid/direct geometry prevents retry");
    }
    for(unsigned field=0;field<17;++field) {
        auto changed=original; auto& e=changed.cases[1].rejectedEvent;
        if(field==0)++e.token.run; else if(field==1)e.token.caseNumber=1; else if(field==2)e.stage=NativeRegressionStage::Ready;
        else if(field==3)e.complete=true; else if(field==4)e.nativeDepthReady=true; else if(field==5)e.physical=2;
        else if(field==6)e.owned=1; else if(field==7)e.missing=1; else if(field==8)e.unsupported=2;
        else if(field==9)e.impostorDraws=1; else if(field==10)e.depthDraws=1; else if(field==11)++e.avatarCookie;
        else if(field==12)++e.identity.generation; else if(field==13)++e.sourceFrame; else if(field==14)++e.mainFrame;
        else if(field==15)++e.metadata.geometry.vertices; else e.identity.backend=8;
        check(!eligible(changed),"exact rejected Main identity/frame/census cannot be generalized into retry eligibility");
    }
    for(const auto* reason:{"impostor-depth-camera-origin-moved","impostor-depth-main-mvp-camera-mismatch","impostor-main-source-depth-missing",
        "impostor-depth-coordinate-origin-or-anchor-changed-extra","impostor-main-ownership-allocation",""})
        rejects(original,[&](auto& s){setNativeRegressionEventDiagnostic(s.cases[1].rejectedEvent,reason);},"only the exact origin/anchor observation is whitelisted");
    rejects(original,[](auto& s){copyNativeRegressionDiagnostic(s.diagnostic,"regression-rendered-input-import");},"other terminal failure reasons cannot be retried");
    rejects(original,[](auto& s){s.cases[1].rejectedEvent.diagnostic[127]='x';},"nonzero hidden diagnostic suffix is rejected without out-of-bounds string reads");
    rejects(original,[](auto& s){s.cases[1].rejectedEvent.diagnostic.fill('x');},"unterminated producer text cannot be queried past the fixed array");
    rejects(original,[](auto& s){setNativeRegressionEventDiagnostic(s.cases[0].evidence[0],"unexpected-producer-failure");},"accepted evidence cannot hide another producer failure");
    // The unchanged scheduler itself permits a new run but cannot merge a new
    // Main into terminal evidence or recycle the prior source generation.
    NativeRegressionSuite fresh; auto expected=original.expected; NativeRegressionCommand command,unused;
    check(fresh.arm(1,frame,time,expected)&&fresh.poll(frame,time,command),"same scheduler can begin a bounded original attempt");
    check(fresh.observe(event(command,NativeRegressionStage::Source)),"prior generation enters the scheduler memory");
    check(!fresh.fail(command.token,"authored-terminal-stop")&&!fresh.active(),"a terminal attempt is not an active Main retry");
    check(fresh.arm(2,frame+1,time+1,expected)&&fresh.poll(frame+1,time+1,command),"same suite rearms only as a whole new run");
    check(!fresh.observe(event(command,NativeRegressionStage::Source))&&!fresh.active(),"new run cannot reuse the old source generation");
}
}
int main()
{
    try { policy(); historyInheritance(); std::cout<<"PASS: native regression bounded retry CPU="<<checks<<" devices=0 GLContexts=0\n"; return 0; }
    catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n'; return 1; }
}
