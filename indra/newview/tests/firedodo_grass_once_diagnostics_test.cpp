// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_grass_once_diagnostics.h"
#include <iostream>
#include <limits>
#include <type_traits>

using namespace firedodo_native;
namespace
{
unsigned checks=0,failures=0;
void expect(bool value,const char* label)
{
    ++checks;
    if(!value){++failures;std::cerr<<"FAIL: "<<label<<'\n';}
}
GrassOnceDiagnosticContext context(std::uint64_t frame,std::uint8_t flags=1)
{
    GrassOnceDiagnosticContext value;
    value.frame=frame;value.epoch=9;value.intentFlags=flags;
    value.mainView=true;value.copyRequested=true;value.poolEnabled=true;
    return value;
}
void noPoolAndDeadline()
{
    GrassOnceDiagnostics policy;
    auto ctx=context(20);
    const auto first=policy.poll(ctx);
    expect(first.count==1 && first.events[0].kind==GrassOnceDiagnosticKind::Intent,"global hook observes intent without a pool");
    expect(first.events[0].intent==1 && first.events[0].request==0,"diagnostic identity is not a native request");
    expect(first.events[0].deadline==140 && policy.active(),"fixed initial 120-frame observation window");
    for(std::uint64_t frame=20;frame<140;++frame)
    {
        ctx.frame=frame;
        expect(policy.poll(ctx).count==0,"held control and repeated frames do not duplicate intent");
        expect(policy.deadline()==140,"poll never rearms deadline");
    }
    ctx.frame=140;ctx.epoch=10;
    const auto last=policy.poll(ctx);
    expect(last.count==1 && last.events[0].terminal,"deadline observation is terminal");
    expect(last.events[0].reason==GrassOnceDiagnosticReason::NoPoolEntry,"no-pool reason is observed absence, not guessed geometry");
    expect(last.events[0].intentEpoch==9 && last.events[0].epoch==10,"intent and current epoch remain distinct metadata");
    expect(last.events[0].globalMainSeen && !last.events[0].poolMainSeen,"global main observation does not invent pool entry");
    expect(!policy.active() && policy.poll(ctx).count==0,"terminal held level does not invent another click");
}
void auxiliaryAndMainSameFrame()
{
    GrassOnceDiagnostics policy;
    auto ctx=context(50);ctx.mainView=false;ctx.scopeMask=1;
    (void)policy.poll(ctx);
    expect(policy.entry(ctx).kind==GrassOnceDiagnosticKind::Entry,"auxiliary entry is recorded");
    for(unsigned repeat=0;repeat<12;++repeat)
        expect(!policy.entry(ctx),"same auxiliary entry is bounded");
    ctx.mainView=true;ctx.scopeMask=0;
    const auto main=policy.entry(ctx);
    expect(main && main.mainView && main.poolMainSeen,"auxiliary entry cannot suppress main entry in the same frame");
    expect(!policy.entry(ctx),"main entry deduplicates");
    expect(policy.arm(ctx,true,73,170).kind==GrassOnceDiagnosticKind::Arm,"accepted native arm is observable");
    expect(!policy.arm(ctx,true,73,170),"same accepted arm is bounded");
    const auto captured=policy.captureEntry(ctx,3);
    expect(captured.kind==GrassOnceDiagnosticKind::CaptureEntry && captured.terminal,"capture boundary ends only diagnostic observation");
    expect(captured.request==73 && captured.requestDeadline==170 && captured.sourceDraws==3,"actual arm metadata and captured source count preserved");
    expect(!policy.active() && !policy.captureEntry(ctx,3),"capture entry does not duplicate or own later GPU outcome");
}
void auxiliaryOnlyAndRejectedArm()
{
    GrassOnceDiagnostics auxiliary;
    auto ctx=context(0);(void)auxiliary.poll(ctx);
    ctx.mainView=false;ctx.scopeMask=16;
    (void)auxiliary.entry(ctx);
    ctx.frame=120;
    const auto expired=auxiliary.poll(ctx);
    expect(expired.events[0].reason==GrassOnceDiagnosticReason::AuxiliaryOnly,"auxiliary-only pool is not claimed as main-view work");
    expect(expired.events[0].globalMainSeen && !expired.events[0].poolMainSeen,"earlier global main survives later auxiliary-only calls");
    GrassOnceDiagnostics rejected;
    ctx=context(100);(void)rejected.poll(ctx);(void)rejected.entry(ctx);
    const auto arm=rejected.arm(ctx,false,0,0);
    expect(arm.reason==GrassOnceDiagnosticReason::ArmRejected && !arm.armAccepted,"rejected arm is explicit before caller flag reset");
    ctx.intentFlags=0;ctx.frame=220;
    expect(rejected.poll(ctx).events[0].reason==GrassOnceDiagnosticReason::ArmRejected,"rejection remains distinct from empty geometry");
}
void emptyAndCapacity()
{
    GrassOnceDiagnostics policy;
    auto ctx=context(5);(void)policy.poll(ctx);
    ctx.mainView=false;(void)policy.entry(ctx);
    (void)policy.gate(ctx,GrassOnceDiagnosticReason::MainViewExcluded);
    ctx.mainView=true;(void)policy.entry(ctx);
    (void)policy.gate(ctx,GrassOnceDiagnosticReason::CopyDisabled);
    (void)policy.arm(ctx,false,0,0);
    (void)policy.arm(ctx,true,4,125);
    expect(policy.emissions()==7,"seven ordinary slots used");
    expect(!policy.emptyMap(ctx),"eighth ordinary emission is suppressed");
    expect(!policy.gate(ctx,static_cast<GrassOnceDiagnosticReason>(255)),"invalid enum cannot shift outside bounded gate mask");
    ctx.frame=125;
    const auto end=policy.poll(ctx);
    expect(end.count==1 && end.events[0].reason==GrassOnceDiagnosticReason::EmptyMap,"suppressed empty observation still informs terminal evidence");
    expect(end.events[0].emission==8 && policy.emissions()==8,"terminal slot is reserved within total eight");
    expect(!policy.emptyMap(ctx),"no emissions after terminal");
}
void clicksAndCounter()
{
    GrassOnceDiagnostics policy;
    auto ctx=context(10);(void)policy.poll(ctx);
    ctx.frame=11;ctx.intentFlags=0;(void)policy.poll(ctx);
    ctx.frame=12;ctx.intentFlags=2;
    const auto repeated=policy.poll(ctx);
    expect(repeated.count==1 && repeated.events[0].reason==GrassOnceDiagnosticReason::AlreadyObserving,"second click during active observation is explicit");
    expect(policy.deadline()==130 && policy.intent()==1,"second click does not extend deadline or replace identity");
    ctx.frame=129;ctx.intentFlags=0;(void)policy.poll(ctx);
    ctx.frame=130;ctx.intentFlags=1;
    const auto adjacent=policy.poll(ctx);
    expect(adjacent.count==2 && adjacent.events[0].terminal && adjacent.events[1].kind==GrassOnceDiagnosticKind::Intent,"deadline and new rising intent are both preserved");
    expect(adjacent.events[0].intent==1 && adjacent.events[1].intent==2,"intent identities never alias on adjacent boundary");
    expect(policy.deadline()==250,"new click gets its own fixed window");
    const auto maximum=std::numeric_limits<std::uint64_t>::max();
    GrassOnceDiagnostics counter(maximum-1);
    ctx=context(0);expect(counter.poll(ctx).events[0].intent==maximum-1,"last legal identity admitted");
    (void)counter.captureEntry(ctx,1);ctx.intentFlags=0;(void)counter.poll(ctx);
    ctx.frame=1;ctx.intentFlags=1;
    expect(counter.poll(ctx).events[0].reason==GrassOnceDiagnosticReason::IdentityExhausted,"identity counter never wraps to an old request");
    expect(!counter.active(),"counter exhaustion cannot start a diagnostic owner");
}
void clockSafety()
{
    GrassOnceDiagnostics reversed;
    auto ctx=context(70);(void)reversed.poll(ctx);ctx.frame=69;
    expect(reversed.poll(ctx).events[0].reason==GrassOnceDiagnosticReason::ClockReversed,"frame reversal is an explicit bounded terminal");
    expect(!reversed.active(),"reversed clock does not silently rearm");
    GrassOnceDiagnostics overflow;
    ctx=context(std::numeric_limits<std::uint64_t>::max()-119);
    expect(overflow.poll(ctx).events[0].reason==GrassOnceDiagnosticReason::ClockOverflow,"deadline addition cannot overflow");
    expect(!overflow.active(),"overflow cannot start active observation");
    GrassOnceDiagnostics invalid(0);ctx=context(0);
    expect(invalid.poll(ctx).events[0].reason==GrassOnceDiagnosticReason::IdentityExhausted,"zero diagnostic identity is reserved");
}
}
int main()
{
    static_assert(std::is_trivially_destructible<GrassOnceDiagnostics>::value,"No terminal destructor calls");
    noPoolAndDeadline();auxiliaryAndMainSameFrame();auxiliaryOnlyAndRejectedArm();emptyAndCapacity();clicksAndCounter();clockSafety();
    std::cout<<"GrassOnceDiagnostics: "<<checks<<" checks, "<<failures<<" failures\n";
    return failures || !checks?1:0;
}
