// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_regression.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace
{
using namespace firedodo_native;
unsigned checks=0;
constexpr std::uint64_t firstFrame=100,firstTime=1000,backend=7;
constexpr std::uintptr_t avatarCookie=1234;
void check(bool value,const char* message) { ++checks; if(!value) throw std::runtime_error(message); }
NativeRegressionExpected expected(std::size_t roots=2) {
    NativeRegressionExpected value; value.avatarCookie=avatarCookie; value.backend=backend;
    value.rootCount=roots; value.meshRoots=roots?1:0;
    if(roots) { value.rootFaces[0]=2; if(roots==2) value.rootFaces[1]=6; }
    return value;
}
NativeRegressionGeometry geometry(std::size_t roots=2) {
    return roots?NativeRegressionGeometry{roots,roots==1?110u:120u,roots==1?198u:234u,1,110,198}:NativeRegressionGeometry{};
}
NativeRegressionEvent event(const NativeRegressionCommand& command,NativeRegressionStage stage,std::size_t roots=2) {
    NativeRegressionEvent value; value.token=command.token; value.stage=stage; value.avatarCookie=avatarCookie;
    value.identity={11,12,29+command.token.caseNumber,backend}; value.sourceFrame=command.frame;
    value.mainFrame=stage==NativeRegressionStage::Source?0:command.frame+1;
    const auto target=expected(roots); value.metadata.rootCount=target.rootCount; value.metadata.meshRoots=target.meshRoots;
    value.metadata.rootFaces=target.rootFaces; value.metadata.geometry=geometry(roots);
    value.complete=true; value.nativeDepthReady=true;
    value.physical=stage==NativeRegressionStage::Source?7+roots:1; value.owned=value.physical;
    if(stage==NativeRegressionStage::Main || stage==NativeRegressionStage::Final) {
        value.impostorDraws=1; value.depthDraws=command.kind==NativeRegressionCase::SelfDepth?1:0;
    }
    value.excludedRoots=roots; value.excludedDraws=roots; value.excludedFaces=value.metadata.faceCount();
    value.excludedRootFaces=value.metadata.rootFaces; value.exclusionComplete=roots!=0;
    for(std::size_t at=0;at<roots;++at) value.excludedRootDraws[at]=1;
    return value;
}
struct Fixture {
    NativeRegressionSuite suite;
    NativeRegressionCommand command;
    std::size_t roots=2;
    explicit Fixture(std::size_t count=2,bool exact=false):roots(count) {
        auto wanted=expected(roots); wanted.exactGeometry=exact;
        if(exact) wanted.geometry=geometry(roots);
        check(suite.arm(1,firstFrame,firstTime,wanted),"fixture arms one new immutable run");
        check(suite.poll(firstFrame,firstTime,command),"fixture issues only its first planar command");
    }
    void before(NativeRegressionStage stage) {
        if(stage==NativeRegressionStage::Source) return;
        check(suite.observe(event(command,NativeRegressionStage::Source,roots)),"fresh source evidence is accepted");
        NativeRegressionCommand unused;
        check(!suite.poll(command.frame+1,firstTime+10*command.token.caseNumber,unused)&&!unused.token.valid(),"pending retirement does not issue another command");
        if(stage==NativeRegressionStage::Ready) return;
        check(suite.observe(event(command,NativeRegressionStage::Ready,roots)),"exact ready lease is accepted");
        if(stage==NativeRegressionStage::Main) return;
        check(suite.observe(event(command,NativeRegressionStage::Main,roots)),"actual main evidence is accepted");
    }
    void firstSuccess() {
        before(NativeRegressionStage::Final);
        check(suite.observe(event(command,NativeRegressionStage::Final,roots)),"closed planar terminal evidence is accepted");
    }
    void depthCommand() {
        firstSuccess(); NativeRegressionCommand next;
        for(std::uint64_t offset=1;offset<NativeRegressionSuite::settlementFrames;++offset)
            check(!suite.poll(firstFrame+1+offset,firstTime+10+offset,next)&&!next.token.valid(),"settlement cannot emit an early depth command");
        check(suite.poll(firstFrame+1+NativeRegressionSuite::settlementFrames,firstTime+20,next),"settled planar case emits one distinct depth command");
        command=next;
    }
};
void failed(const Fixture& fixture,const char* diagnostic) {
    const auto state=fixture.suite.snapshot();
    check(!fixture.suite.active()&&state.result==NativeRegressionResult::Failed&&
        state.cases[state.activeCase].result==NativeRegressionResult::Failed&&
        std::string(fixture.suite.diagnostic())==diagnostic,"malformed matching evidence fails with a precise terminal reason");
    check(state.visual==NativeRegressionVisualStatus::NotEvaluated&&
        state.cases[0].visual==NativeRegressionVisualStatus::NotEvaluated&&state.cases[1].visual==NativeRegressionVisualStatus::NotEvaluated,
        "technical failure never invents visual evaluation");
}
void serialSuccess() {
    for(std::size_t roots=0;roots<=2;++roots) for(unsigned exact=0;exact<2;++exact) {
        Fixture fixture(roots,exact!=0);
        const auto first=fixture.command;
        NativeRegressionCommand duplicate;
        check(!fixture.suite.poll(firstFrame,firstTime+1,duplicate)&&!duplicate.token.valid(),"a command is a consumable claim rather than a repeated query");
        fixture.depthCommand();
        check(fixture.command.kind==NativeRegressionCase::SelfDepth&&fixture.command.token.run==first.token.run&&
            fixture.command.token.caseNumber==2&&fixture.command.token!=first.token,"the second command has a unique case token in the same run");
        check(!fixture.suite.observe(event(first,NativeRegressionStage::Final,roots)),"the prior successful final event cannot certify the depth case");
        fixture.before(NativeRegressionStage::Final);
        check(fixture.suite.observe(event(fixture.command,NativeRegressionStage::Final,roots)),"fresh depth source ready main and final evidence complete the suite");
        const auto state=fixture.suite.snapshot();
        check(!fixture.suite.active()&&state.result==NativeRegressionResult::Success&&state.activeCase==1&&
            state.cases[0].result==NativeRegressionResult::Success&&state.cases[1].result==NativeRegressionResult::Success&&
            state.cases[0].commandsIssued==1&&state.cases[1].commandsIssued==1&&
            state.cases[0].observedStages==4&&state.cases[1].observedStages==4,
            "the suite publishes exactly two serial four-stage technical successes without retries");
        check(state.cases[0].metadata.geometry==geometry(roots)&&state.cases[1].metadata.geometry==geometry(roots)&&
            state.cases[0].sourceFrame==first.frame&&state.cases[0].mainFrame==first.frame+1&&
            state.cases[1].sourceFrame==fixture.command.frame&&state.cases[1].mainFrame==fixture.command.frame+1,
            "snapshots preserve exact per-case source and main generations and geometry including the zero-root case");
        for(std::size_t at=0;at<state.cases.size();++at) for(std::size_t stage=0;stage<4;++stage) {
            const auto& item=state.cases[at]; const auto& witness=item.evidence[stage];
            check(witness.token==item.token&&witness.stage==static_cast<NativeRegressionStage>(stage)&&
                witness.identity==item.identity&&witness.metadata==item.metadata&&witness.sourceFrame==item.sourceFrame&&
                witness.complete&&!witness.missing&&!witness.unsupported,
                "report snapshots retain each admitted stage event verbatim rather than inventing success census values");
        }
        check(state.visual==NativeRegressionVisualStatus::NotEvaluated&&
            state.cases[0].visual==NativeRegressionVisualStatus::NotEvaluated&&state.cases[1].visual==NativeRegressionVisualStatus::NotEvaluated,
            "two technical passes remain explicitly visually unevaluated");
        check(!fixture.suite.poll(fixture.command.frame+2,firstTime+100,duplicate)&&!duplicate.token.valid()&&
            !fixture.suite.observe(event(fixture.command,NativeRegressionStage::Final,roots)),"terminal suites neither repeat commands nor reuse final evidence");
    }
}
void tokensAndIdentity() {
    Fixture fixture;
    for(unsigned mode=0;mode<4;++mode) {
        auto foreign=event(fixture.command,NativeRegressionStage::Source);
        if(mode==0) foreign.token.run=0; else if(mode==1) ++foreign.token.run;
        else if(mode==2) foreign.token.caseNumber=2; else foreign.token.caseNumber=3;
        check(!fixture.suite.observe(foreign)&&fixture.suite.active()&&fixture.suite.snapshot().cases[0].observedStages==0,
            "foreign missing or future case tokens do not consume the actual source slot");
    }
    check(fixture.suite.observe(event(fixture.command,NativeRegressionStage::Source)),"an unrelated source cannot poison the matching source admission");
    for(unsigned stage=0;stage<4;++stage) for(unsigned field=0;field<7;++field) {
        Fixture bad; const auto kind=static_cast<NativeRegressionStage>(stage); bad.before(kind);
        auto changed=event(bad.command,kind);
        if(field==0) changed.avatarCookie=0;
        else if(field==1) changed.identity.backend=backend+1;
        else if(field==2) changed.identity.avatar=0;
        else if(field==3) changed.identity.resource=0;
        else if(field==4) changed.identity.generation=0;
        else if(field==5) changed.identity.generation=(std::numeric_limits<std::uint64_t>::max)();
        else changed.avatarCookie=avatarCookie+1;
        check(!bad.suite.observe(changed),"matching tokens cannot accept a malformed target or identity");
        failed(bad,"regression-target-or-identity");
    }
    for(unsigned stage=1;stage<4;++stage) for(unsigned field=0;field<3;++field) {
        Fixture bad; const auto kind=static_cast<NativeRegressionStage>(stage); bad.before(kind);
        auto changed=event(bad.command,kind);
        if(field==0) ++changed.identity.avatar; else if(field==1) ++changed.identity.resource; else ++changed.identity.generation;
        check(!bad.suite.observe(changed),"a valid foreign lease on an active token is an error rather than an unrelated event");
        failed(bad,"regression-identity-changed");
    }
    Fixture reused; reused.depthCommand();
    auto stale=event(reused.command,NativeRegressionStage::Source); stale.identity.generation=30;
    check(!reused.suite.observe(stale),"a new case token and frame cannot launder a previous generation");
    failed(reused,"regression-source-identity-reused");
    Fixture avatarChanged; avatarChanged.depthCommand();
    auto changed=event(avatarChanged.command,NativeRegressionStage::Source); ++changed.identity.avatar;
    check(!avatarChanged.suite.observe(changed),"the same target lifetime cannot acquire a different registry avatar between cases");
    failed(avatarChanged,"regression-source-avatar-changed");
}
void metadataAndImports() {
    for(unsigned stage=0;stage<4;++stage) for(unsigned field=0;field<8;++field) {
        Fixture bad; const auto kind=static_cast<NativeRegressionStage>(stage); bad.before(kind);
        auto changed=event(bad.command,kind);
        if(field==0) changed.complete=false;
        else if(field==1) changed.glAtlasUploads=1;
        else if(field==2) changed.glDepthUploads=1;
        else if(field==3) changed.sceneImageImports=1;
        else if(field==4) changed.atlasProducerWaits=1;
        else if(field==5) changed.hybridBackground=true;
        else if(field==6) changed.complete=false;
        else changed.glAtlasUploads=(std::numeric_limits<std::size_t>::max)();
        check(!bad.suite.observe(changed),"incomplete or imported matching evidence fails at every stage");
        failed(bad,(field==0 || field==6)?"regression-stage-incomplete":
            field==4?"regression-atlas-producer-wait":"regression-rendered-input-import");
    }
    for(unsigned stage=0;stage<4;++stage) for(unsigned field=0;field<8;++field) {
        Fixture bad; const auto kind=static_cast<NativeRegressionStage>(stage); bad.before(kind);
        auto changed=event(bad.command,kind);
        if(field==0) changed.metadata.rootCount=3;
        else if(field==1) changed.metadata.meshRoots=0;
        else if(field==2) changed.metadata.rootFaces[0]=1;
        else if(field==3) changed.metadata.rootFaces[1]=0;
        else if(field==4) changed.metadata.geometry.draws=9;
        else if(field==5) changed.metadata.geometry.meshDraws=0;
        else if(field==6) changed.metadata.geometry.indices=235;
        else changed.metadata.geometry.vertices=1024*1024+1;
        check(!bad.suite.observe(changed),"the exact root set and bounded coherent source geometry are required at every stage");
        failed(bad,"regression-source-metadata");
    }
    for(unsigned stage=1;stage<4;++stage) for(unsigned field=0;field<6;++field) {
        Fixture bad; const auto kind=static_cast<NativeRegressionStage>(stage); bad.before(kind);
        auto changed=event(bad.command,kind); auto& g=changed.metadata.geometry;
        if(field==0) ++g.draws; else if(field==1) ++g.vertices; else if(field==2) g.indices+=3;
        else if(field==3) { g.meshDraws=2; g.meshVertices=120; g.meshIndices=234; }
        else if(field==4) --g.meshVertices; else g.meshIndices-=3;
        check(!bad.suite.observe(changed),"valid but different geometry cannot drift between source ready main and final");
        failed(bad,"regression-stage-metadata-changed");
    }
    for(unsigned stage:std::array<unsigned,2>{{1,3}}) for(unsigned field=0;field<2;++field) {
        Fixture bad; const auto kind=static_cast<NativeRegressionStage>(stage); bad.before(kind);
        auto changed=event(bad.command,kind);
        if(field) changed.unsupported=1; else changed.missing=1;
        check(!bad.suite.observe(changed),"ready or final success cannot conceal a missing or unsupported matching observation");
        failed(bad,stage==1?"regression-ready-or-depth":"regression-final-route-or-depth");
    }
    Fixture exact(2,true); auto changed=event(exact.command,NativeRegressionStage::Source); ++changed.metadata.geometry.vertices;
    check(!exact.suite.observe(changed),"optional exact authored geometry expectation is enforced on the first source");
    failed(exact,"regression-source-geometry-expectation");
    Fixture zero(0); auto unexpected=event(zero.command,NativeRegressionStage::Source,0); unexpected.metadata.geometry.draws=1;
    check(!zero.suite.observe(unexpected),"zero-root sources cannot hide attachment draw metadata");
    failed(zero,"regression-source-metadata");
}
void chronologyAndCensus() {
    Fixture completeSource;
    auto fullSource=event(completeSource.command,NativeRegressionStage::Source);
    fullSource.physical=200; fullSource.owned=200;
    check(completeSource.suite.observe(fullSource),"complete deferred SIMPLE and two bounded post families retain their full supported physical census");
    for(unsigned stage=0;stage<4;++stage) {
        Fixture bad; const auto expectedStage=static_cast<NativeRegressionStage>(stage); bad.before(expectedStage);
        auto wrong=event(bad.command,static_cast<NativeRegressionStage>((stage+1)%4));
        check(!bad.suite.observe(wrong),"a later PASS cannot replace a missing or duplicate stage");
        failed(bad,"regression-stage-order-or-command");
    }
    for(unsigned stage=0;stage<4;++stage) for(unsigned mode=0;mode<3;++mode) {
        Fixture bad; const auto kind=static_cast<NativeRegressionStage>(stage); bad.before(kind);
        auto changed=event(bad.command,kind);
        if(mode==0) changed.sourceFrame=0; else if(mode==1) --changed.sourceFrame; else changed.sourceFrame=firstFrame+10;
        check(!bad.suite.observe(changed),"source frames must be fresh and already observed by the current run");
        failed(bad,"regression-source-frame");
    }
    for(unsigned stage=1;stage<4;++stage) {
        Fixture bad; const auto kind=static_cast<NativeRegressionStage>(stage); bad.before(kind);
        NativeRegressionCommand unused; check(!bad.suite.poll(firstFrame+2,firstTime+11,unused),"a later poll still issues no repeated command");
        auto changed=event(bad.command,kind); ++changed.sourceFrame;
        check(!bad.suite.observe(changed),"a valid fresh but different source frame cannot replace its admitted generation");
        failed(bad,"regression-source-frame-changed");
    }
    for(unsigned stage=1;stage<4;++stage) for(unsigned mode=0;mode<3;++mode) {
        Fixture bad; const auto kind=static_cast<NativeRegressionStage>(stage); bad.before(kind);
        auto changed=event(bad.command,kind);
        if(mode==0) changed.mainFrame=0; else if(mode==1) changed.mainFrame=changed.sourceFrame; else ++changed.mainFrame;
        check(!bad.suite.observe(changed),"ready and main evidence require a later real polled frame");
        failed(bad,"regression-main-frame");
    }
    for(unsigned stage=2;stage<4;++stage) {
        Fixture bad; const auto kind=static_cast<NativeRegressionStage>(stage); bad.before(kind);
        NativeRegressionCommand unused; check(!bad.suite.poll(firstFrame+2,firstTime+11,unused),"main continuation may be polled without producing work");
        auto changed=event(bad.command,kind); ++changed.mainFrame;
        check(!bad.suite.observe(changed),"main and final must use the one exact ready frame");
        failed(bad,"regression-main-frame-changed");
    }
    for(unsigned field=0;field<7;++field) {
        Fixture bad; auto changed=event(bad.command,NativeRegressionStage::Source);
        if(field==0) changed.physical=0; else if(field==1) changed.physical=201; else if(field==2) --changed.owned;
        else if(field==3) changed.missing=1; else if(field==4) changed.unsupported=1;
        else if(field==5) changed.mainFrame=firstFrame; else { changed.physical=1; changed.owned=1; }
        check(!bad.suite.observe(changed),"physical source census must be complete bounded and contain its attachment draws");
        failed(bad,"regression-source-census-or-depth");
    }
    for(unsigned stage=2;stage<4;++stage) for(unsigned field=0;field<3;++field) {
        Fixture bad; const auto kind=static_cast<NativeRegressionStage>(stage); bad.before(kind);
        auto changed=event(bad.command,kind);
        if(field==0) changed.impostorDraws=2; else if(field==1) changed.depthDraws=1; else changed.directAvatarDraws=1;
        check(!bad.suite.observe(changed),"extra proxies wrong depth mode and ordinary avatar fallback cannot certify the terminal route");
        failed(bad,stage==2?"regression-main-census-or-depth":"regression-final-route-or-depth");
    }
    for(unsigned field=0;field<4;++field) {
        Fixture bad; bad.before(NativeRegressionStage::Main); auto changed=event(bad.command,NativeRegressionStage::Main);
        if(field==0) changed.physical=2; else if(field==1) changed.owned=0; else if(field==2) changed.missing=1; else changed.unsupported=1;
        check(!bad.suite.observe(changed),"main census must show exactly one actually owned proxy");
        failed(bad,"regression-main-census-or-depth");
    }
    for(unsigned field=0;field<9;++field) {
        Fixture bad; bad.before(NativeRegressionStage::Final); auto changed=event(bad.command,NativeRegressionStage::Final);
        if(field==0) --changed.excludedRoots; else if(field==1) --changed.excludedDraws; else if(field==2) --changed.excludedFaces;
        else if(field==3) --changed.excludedRootFaces[0]; else if(field==4) --changed.excludedRootFaces[1];
        else if(field==5) changed.exclusionComplete=false; else if(field==6) changed.excludedRootDraws[0]=0;
        else if(field==7) changed.excludedRootDraws[1]=0; else changed.excludedRootDraws[0]=2;
        check(!bad.suite.observe(changed),"every root draw and exact face census must be excluded once with complete closure");
        failed(bad,"regression-final-exclusion");
    }
    for(unsigned stage=0;stage<4;++stage) {
        Fixture bad; bad.depthCommand(); const auto kind=static_cast<NativeRegressionStage>(stage); bad.before(kind);
        auto changed=event(bad.command,kind);
        if(stage<2) changed.nativeDepthReady=false; else changed.depthDraws=0;
        check(!bad.suite.observe(changed),"depth case requires owned source depth ready depth and one actual depth-preserving terminal route");
        const char* reason=stage==0?"regression-source-census-or-depth":stage==1?"regression-ready-or-depth":
            stage==2?"regression-main-census-or-depth":"regression-final-route-or-depth";
        failed(bad,reason);
        check(bad.suite.snapshot().cases[0].result==NativeRegressionResult::Success,"depth failure preserves the earlier technical planar result");
    }
}
void budgetsAndTerminal() {
    for(unsigned mode=0;mode<6;++mode) {
        Fixture bad; NativeRegressionCommand unused;
        const auto frame=mode==0?firstFrame-1:mode==1?0:mode==2?firstFrame+NativeRegressionSuite::maxCaseFrames:firstFrame;
        const auto time=mode==3?firstTime-1:mode==4?0:mode==5?firstTime+NativeRegressionSuite::maxCaseMilliseconds:firstTime;
        check(!bad.suite.poll(frame,time,unused)&&!unused.token.valid(),"invalid regressed or expired observations cannot issue another command");
        const char* diagnostic=mode<2?"regression-frame-regressed-or-invalid":mode==2?"regression-case-frame-budget-exhausted":
            mode<5?"regression-clock-regressed-or-unavailable":"regression-case-time-budget-exhausted";
        failed(bad,diagnostic);
        check(bad.suite.snapshot().cases[1].commandsIssued==0,"failure prevents the next automatic case");
    }
    Fixture boundary; NativeRegressionCommand unused;
    check(!boundary.suite.poll(firstFrame+NativeRegressionSuite::maxCaseFrames-1,
        firstTime+NativeRegressionSuite::maxCaseMilliseconds-1,unused)&&boundary.suite.active(),"the last in-budget frame and millisecond remain pending");
    for(unsigned mode=0;mode<2;++mode) {
        Fixture bad; bad.firstSuccess();
        const auto frame=mode?firstFrame+1:firstFrame+1+NativeRegressionSuite::maxCaseFrames;
        const auto time=mode?firstTime+10+NativeRegressionSuite::maxCaseMilliseconds:firstTime+11;
        check(!bad.suite.poll(frame,time,unused),"settlement is bounded rather than waiting forever");
        failed(bad,"regression-settlement-budget-exhausted");
        check(bad.suite.snapshot().cases[0].result==NativeRegressionResult::Success&&bad.suite.snapshot().cases[1].commandsIssued==0,
            "an inter-case failure preserves the completed case and never issues the next command");
    }
    Fixture blocked;
    blocked.suite.block({9,1},"foreign");
    check(blocked.suite.active(),"foreign block cannot cancel the active run");
    blocked.suite.block(blocked.command.token,"missing-prepared-self");
    auto snapshot=blocked.suite.snapshot();
    check(!blocked.suite.active()&&snapshot.result==NativeRegressionResult::Blocked&&
        snapshot.cases[0].result==NativeRegressionResult::Blocked&&snapshot.cases[1].commandsIssued==0&&
        std::string(blocked.suite.diagnostic())=="missing-prepared-self","named prerequisite block is terminal without changing settings or retrying");
    check(!blocked.suite.poll(firstFrame+1,firstTime+1,unused)&&!blocked.suite.observe(event(blocked.command,NativeRegressionStage::Source)),
        "late success cannot erase a blocked result");
    Fixture cancelled; cancelled.suite.fail(cancelled.command.token,"user-cancelled");
    failed(cancelled,"user-cancelled");
    check(!cancelled.suite.arm(1,firstFrame+2,firstTime+2,expected()),"run identifiers cannot be reused after failure");
    check(cancelled.suite.arm(2,firstFrame+2,firstTime+2,expected()),"an explicitly new run is allowed after terminal failure");
    check(!cancelled.suite.arm(3,firstFrame+3,firstTime+3,expected())&&cancelled.suite.active()&&cancelled.suite.snapshot().run==2,
        "rearm cannot overwrite an active run or its frozen expectations");
    Fixture truncated;
    std::array<char,300> longReason; longReason.fill('x'); longReason.back()=0;
    truncated.suite.fail(truncated.command.token,longReason.data());
    check(std::string(truncated.suite.diagnostic()).size()==127&&truncated.suite.snapshot().diagnostic.back()==0,
        "diagnostic copying is bounded allocation-free and null terminated");
    Fixture noReuse; noReuse.before(NativeRegressionStage::Ready);
    noReuse.suite.fail(noReuse.command.token,"source-was-valid-but-later-failed");
    check(noReuse.suite.arm(2,firstFrame+2,firstTime+12,expected()),"a new explicit run can follow an accepted-source failure");
    NativeRegressionCommand newRun;
    check(noReuse.suite.poll(firstFrame+2,firstTime+12,newRun),"a new run issues its own source command");
    auto relabeled=event(newRun,NativeRegressionStage::Source);
    check(!noReuse.suite.observe(relabeled),"a fresh run token and source frame cannot relabel an already accepted generation");
    failed(noReuse,"regression-source-identity-reused");
    Fixture settlementRegression; settlementRegression.firstSuccess();
    check(!settlementRegression.suite.poll(firstFrame,firstTime+11,unused),"settlement frame regression is terminal");
    failed(settlementRegression,"regression-frame-regressed-or-invalid");
    check(settlementRegression.suite.snapshot().cases[0].result==NativeRegressionResult::Success&&
        settlementRegression.suite.snapshot().cases[1].commandsIssued==0,"settlement errors retain prior evidence without authorizing depth work");
}
void rejectedEventDiagnostics() {
    Fixture fixture; fixture.before(NativeRegressionStage::Main);
    const auto accepted=fixture.suite.snapshot();
    auto rejected=event(fixture.command,NativeRegressionStage::Main);
    rejected.complete=false; rejected.owned=0; rejected.unsupported=1; rejected.impostorDraws=0;
    setNativeRegressionEventDiagnostic(rejected,"impostor-depth-noncanonical-uv");
    check(!fixture.suite.observe(rejected),"an incomplete Main observation remains a terminal technical failure");
    failed(fixture,"regression-stage-incomplete");
    const auto snapshot=fixture.suite.snapshot(); const auto& item=snapshot.cases[0];
    check(item.hasRejectedEvent && item.observedStages==2 && item.nextStage==NativeRegressionStage::Main &&
        item.commandsIssued==1 && snapshot.cases[1].commandsIssued==0,
        "one rejected Main observation is retained separately without advancing or authorizing another case");
    check(item.rejectedEvent.token==rejected.token && item.rejectedEvent.stage==NativeRegressionStage::Main &&
        item.rejectedEvent.identity==rejected.identity && item.rejectedEvent.metadata==rejected.metadata &&
        item.rejectedEvent.sourceFrame==rejected.sourceFrame && item.rejectedEvent.mainFrame==rejected.mainFrame &&
        item.rejectedEvent.physical==1 && item.rejectedEvent.owned==0 && item.rejectedEvent.unsupported==1 &&
        !item.rejectedEvent.complete && std::string(item.rejectedEvent.diagnostic.data())=="impostor-depth-noncanonical-uv" &&
        std::string(item.rejectionReason.data())=="regression-stage-incomplete",
        "retained rejection keeps the actual bounded producer diagnostic and original census without fabricated success");
    check(item.identity==accepted.cases[0].identity && item.metadata==accepted.cases[0].metadata &&
        item.evidence[0].stage==NativeRegressionStage::Source && item.evidence[1].stage==NativeRegressionStage::Ready &&
        item.evidence[0].complete && item.evidence[1].complete && item.evidence[2].physical==0,
        "failed Main evidence cannot replace any already accepted evidence or fill the next accepted slot");
    setNativeRegressionEventDiagnostic(rejected,"late replacement"); rejected.complete=true;
    check(!fixture.suite.observe(rejected) && fixture.suite.snapshot().cases[0].rejectedEvent.diagnostic==item.rejectedEvent.diagnostic,
        "late callbacks cannot overwrite the first terminal rejected observation");
    Fixture foreign; foreign.before(NativeRegressionStage::Main);
    auto wrong=event(foreign.command,NativeRegressionStage::Main); ++wrong.token.run;
    wrong.complete=false; setNativeRegressionEventDiagnostic(wrong,"foreign must not be retained");
    check(!foreign.suite.observe(wrong) && foreign.suite.active() &&
        foreign.suite.snapshot().cases[0].observedStages==2 && !foreign.suite.snapshot().cases[0].hasRejectedEvent,
        "wrong-token producer diagnostic is ignored without mutating the active case");
    check(foreign.suite.observe(event(foreign.command,NativeRegressionStage::Main)),
        "a foreign diagnostic cannot poison the following actual Main evidence");
    for(unsigned kind=0;kind<3;++kind) {
        Fixture unexpected; unexpected.before(NativeRegressionStage::Main);
        auto changed=event(unexpected.command,kind==2?NativeRegressionStage::Final:NativeRegressionStage::Source);
        setNativeRegressionEventDiagnostic(changed,"unexpected stage cannot inject diagnostic");
        check(!unexpected.suite.observe(changed) && !unexpected.suite.snapshot().cases[0].hasRejectedEvent &&
            unexpected.suite.snapshot().cases[0].observedStages==2,
            "a duplicate or wrong stage keeps original terminal rejection semantics without retaining unexpected producer evidence");
        failed(unexpected,"regression-stage-order-or-command");
    }
    Fixture changedIdentity; changedIdentity.before(NativeRegressionStage::Main);
    wrong=event(changedIdentity.command,NativeRegressionStage::Main); ++wrong.identity.generation;
    setNativeRegressionEventDiagnostic(wrong,"foreign generation detail");
    check(!changedIdentity.suite.observe(wrong) && !changedIdentity.suite.snapshot().cases[0].hasRejectedEvent,
        "changed identity cannot inject diagnostic evidence under a valid current case token");
    failed(changedIdentity,"regression-identity-changed");
    Fixture longDetail; longDetail.before(NativeRegressionStage::Main);
    auto longEvent=event(longDetail.command,NativeRegressionStage::Main); longEvent.complete=false;
    std::array<char,300> text; text.fill('x'); text.back()=0;
    setNativeRegressionEventDiagnostic(longEvent,text.data());
    check(std::string(longEvent.diagnostic.data()).size()==127 && longEvent.diagnostic.back()==0,
        "event diagnostics are allocation-free, bounded and null terminated at the producer copy");
    check(!longDetail.suite.observe(longEvent) && longDetail.suite.snapshot().cases[0].rejectedEvent.diagnostic==longEvent.diagnostic,
        "bounded producer detail survives terminal rejection verbatim");
    setNativeRegressionEventDiagnostic(longEvent,nullptr);
    check(longEvent.diagnostic==std::array<char,128>{},"missing producer detail clears all stale bytes");
    Fixture depth; depth.depthCommand(); depth.before(NativeRegressionStage::Main);
    auto depthEvent=event(depth.command,NativeRegressionStage::Main); depthEvent.complete=false;
    setNativeRegressionEventDiagnostic(depthEvent,"impostor-depth-main-mvp-camera-mismatch");
    check(!depth.suite.observe(depthEvent) && depth.suite.snapshot().cases[0].result==NativeRegressionResult::Success &&
        depth.suite.snapshot().cases[0].observedStages==4 && !depth.suite.snapshot().cases[0].hasRejectedEvent &&
        depth.suite.snapshot().cases[1].hasRejectedEvent && depth.suite.snapshot().cases[1].observedStages==2,
        "depth-case rejection preserves the completed planar case and stores detail only on the correct case");
    Fixture diagnosticOnly; auto informational=event(diagnosticOnly.command,NativeRegressionStage::Source);
    setNativeRegressionEventDiagnostic(informational,"producer text does not control admission");
    check(diagnosticOnly.suite.observe(informational) && !diagnosticOnly.suite.snapshot().cases[0].hasRejectedEvent &&
        diagnosticOnly.suite.snapshot().cases[0].observedStages==1,
        "the optional diagnostic field cannot alter an otherwise valid stage's acceptance");
}
void invalidExpected() {
    for(unsigned field=0;field<10;++field) {
        NativeRegressionSuite suite; auto wanted=expected();
        if(field==0) wanted.avatarCookie=0; else if(field==1) wanted.backend=0; else if(field==2) wanted.rootCount=3;
        else if(field==3) wanted.meshRoots=3; else if(field==4) wanted.rootFaces[0]=0; else if(field==5) wanted.rootFaces[0]=9;
        else if(field==6) { wanted.rootCount=1; wanted.meshRoots=1; }
        else if(field==7) wanted.geometry.draws=1;
        else if(field==8) wanted.exactGeometry=true;
        else wanted.backend=(std::numeric_limits<std::uint64_t>::max)();
        check(!suite.arm(1,firstFrame,firstTime,wanted)&&!suite.active(),"invalid or partially specified immutable expectations cannot arm work");
    }
    NativeRegressionSuite suite; NativeRegressionCommand command;
    check(!suite.poll(firstFrame,firstTime,command)&&!command.token.valid(),"an idle suite cannot invent a command");
    check(!suite.arm(0,firstFrame,firstTime,expected())&&!suite.arm(1,0,firstTime,expected())&&
        !suite.arm(1,firstFrame,0,expected()),"run frame and monotonic clock must all be available at arm");
    check(suite.arm(1,firstFrame,firstTime,expected()),"invalid attempts do not consume a future valid run token");
    suite.block(suite.snapshot().cases[0].token,"setup-not-ready");
    check(!suite.arm(2,firstFrame-1,firstTime+1,expected())&&!suite.arm(2,firstFrame+1,firstTime-1,expected()),
        "new run tokens cannot reset the process's frame or clock chronology");
}
}
int main() {
    static_assert(!std::is_copy_constructible<NativeRegressionSuite>::value,"one owner issues each command");
    static_assert(std::is_nothrow_copy_constructible<NativeRegressionSnapshot>::value,"snapshots do not allocate or own viewer resources");
    try {
        serialSuccess(); tokensAndIdentity(); metadataAndImports(); chronologyAndCensus(); budgetsAndTerminal(); rejectedEventDiagnostics(); invalidExpected();
        std::cout<<"PASS native live regression CPU "<<checks<<" checks\n"; return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL "<<error.what()<<" after "<<checks<<" checks\n"; return 1; }
}
