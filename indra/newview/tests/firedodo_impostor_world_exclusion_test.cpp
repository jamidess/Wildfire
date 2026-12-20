// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_impostor_world_exclusion.h"
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace
{
using namespace firedodo_native;
using Result=ImpostorWorldExclusionResult;
using Collector=ImpostorWorldExclusionCollector;
using Route=ImpostorWorldExclusionRoute;
using Family=ImpostorWorldExclusionFamily;
unsigned checks=0;
void check(bool value,const char* reason)
{
    ++checks;
    if(!value) throw std::runtime_error(reason);
}
void result(const ImpostorWorldExclusionLedger& ledger,Result expected,const char* reason)
{
    check(ledger.snapshot().result==expected,reason);
    check(!ledger.snapshot().fullSceneParityAccepted,"exclusion evidence never certifies full-scene image parity");
}
ImpostorWorldObservationKey sourceKey()
{
    ImpostorWorldObservationKey value;
    value.identity={11,12,13,14}; value.sourceFrame=100; value.avatarCookie=42;
    value.metadata.rootCount=value.metadata.meshRoots=1; value.metadata.rootFaces={{2,0}};
    value.metadata.geometry={1,108,192,1,108,192};
    value.width=256; value.height=512; value.preserveDepth=true;
    return value;
}
struct Fixture
{
    ImpostorWorldExclusionLedger ledger;
    ImpostorWorldObservationKey source=sourceKey();
    std::uint64_t frame=101;
    std::array<std::uintptr_t,2> roots{{51,0}},bridges{{61,0}};
    explicit Fixture(bool mask=false,bool twoRoots=false,bool planar=false,bool mixed=false,bool indexed=false,bool prim=false,bool maskPrim=false,bool primMode1=false,bool primPlanar=false,unsigned primPlanarRaster=1,bool maskPrimPlanar=false,unsigned maskPrimPlanarRaster=1,bool twoPrim=false) {
        source.attachmentAlphaMask=mask;
        if(mask) {source.alphaMaskAttachmentDrawMask=1;source.alphaMaskAttachmentDraws=1;source.alphaMaskAttachmentCutoffs[0]=.5f;}
        if(twoRoots) {
            source.metadata.rootCount=source.metadata.meshRoots=2;source.metadata.rootFaces={{2,3}};
            source.metadata.geometry={2,216,384,2,216,384};
            source.alphaMaskAttachmentDrawMask=3;source.alphaMaskAttachmentDraws=2;source.alphaMaskAttachmentCutoffs[1]=.25f;
            roots[1]=52;bridges[1]=62;
        }
        if(planar) {source.planarWorldMask=true;source.preserveDepth=false;}
        if(mixed) {
            source.attachmentAlphaMask=false;source.planarWorldMask=false;source.mixedWorldAttachments=true;
            source.mixedRootAlphaMask={{false,true}};
            source.metadata.rootCount=source.metadata.meshRoots=2;source.metadata.rootFaces={{2,3}};
            source.metadata.geometry={3,216,384,3,216,384};
            source.alphaMaskAttachmentDrawMask=6;source.alphaMaskAttachmentDraws=2;
            source.alphaMaskAttachmentCutoffs={{0,.25f,.5f,0,0,0,0,0}};
            roots[1]=52;bridges[1]=62;
        }
        if(indexed) {
            source.indexedAttachment=true;source.nativeAttachmentRuns=3;
            source.metadata.rootFaces[0]=3;
            if(planar){source.planarWorldMask=false;source.planarWorldIndexed=true;}
            if(mask) {
                source.nativeAlphaMaskRunMask=7;
                for(std::size_t at=0;at<3;++at)source.nativeAlphaMaskRunCutoffs[at]=source.alphaMaskAttachmentCutoffs[0];
            }
        }
        if(prim) {
            source.explicitOtherPerFacePrimDepth=true;source.sourceRasterMode=3;
            source.metadata.meshRoots=0;source.metadata.geometry={2,12,48,0,0,0};
        }
        if(maskPrim) {
            source.explicitOtherPerFacePrimMaskDepth=true;source.sourceRasterMode=3;
            source.attachmentAlphaMask=true;source.alphaMaskAttachmentDrawMask=3;source.alphaMaskAttachmentDraws=2;
            source.alphaMaskAttachmentCutoffs={{.375f,.75f,0,0,0,0,0,0}};
            source.metadata.meshRoots=0;source.metadata.geometry={2,12,48,0,0,0};
        }
        if(primMode1) source.sourceRasterMode=1;
        if(primPlanar) {
            source.explicitOtherPerFacePrimPlanar=true;source.preserveDepth=false;source.sourceRasterMode=primPlanarRaster;
            source.metadata.meshRoots=0;source.metadata.geometry={2,12,48,0,0,0};
        }
        if(maskPrimPlanar) {
            source.explicitOtherPerFacePrimMaskPlanar=true;source.preserveDepth=false;source.sourceRasterMode=maskPrimPlanarRaster;
            source.attachmentAlphaMask=true;source.alphaMaskAttachmentDrawMask=3;source.alphaMaskAttachmentDraws=2;
            source.alphaMaskAttachmentCutoffs={{.375f,.75f,0,0,0,0,0,0}};
            source.metadata.meshRoots=0;source.metadata.geometry={2,12,48,0,0,0};
        }
        if(twoPrim) {
            source.explicitOtherPerFacePrimDepth=true;source.sourceRasterMode=3;source.preserveDepth=true;
            source.metadata.rootCount=2;source.metadata.meshRoots=0;source.metadata.rootFaces={{2,2}};
            source.metadata.geometry={4,24,96,0,0,0};roots[1]=52;bridges[1]=62;
        }
        check(ledger.arm(source,frame,roots,bridges),"valid bounded natural source arms once");
    }
    void collector(Collector domain,bool begin,bool success=true)
    {
        check(ledger.observeCollector(frame,domain,begin,success),"successful collector boundary records");
    }
    void simple()
    {
        collector(Collector::Simple,true);
        check(ledger.noteSimpleCandidate(frame,false),"unrelated scene geometry is allowed");
        collector(Collector::Simple,false);
    }
    void body(unsigned omit=99)
    {
        collector(Collector::Body,true);
        if(omit!=0) check(ledger.noteBodyRoute(frame,source.avatarCookie,Route::Rigid,true),"natural rigid route recorded");
        if(omit!=1) check(ledger.noteBodyRoute(frame,source.avatarCookie,Route::Body,true),"natural body route recorded");
        collector(Collector::Body,false);
    }
    void alpha(unsigned omit=99)
    {
        collector(Collector::Alpha,true);
        if(omit!=2) check(ledger.noteBodyRoute(frame,source.avatarCookie,Route::Alpha,true),"natural alpha route recorded");
        collector(Collector::Alpha,false);
    }
    void cull()
    {
        check(ledger.noteAttachmentCull(frame,source.avatarCookie,roots[0],bridges[0],true),"exact owned root naturally culled");
    }
    void main()
    {
        check(ledger.sealMain(frame,source,1,source.preserveDepth?1:0,true,true,true),"one retired billboard binds exact source and mode");
    }
    void finish()
    {
        check(ledger.finishFinal(frame,source,true,true,true),"complete retired final consumes positive route and collector evidence");
    }
    void observe()
    {
        simple(); cull(); main(); body(); alpha();
    }
};
void positives()
{
    ImpostorWorldExclusionLedger untouched;
    result(untouched,Result::Pending,"a never observed ledger cannot pass");
    check(!untouched.snapshot().armed&&!untouched.snapshot().finalObserved,"default has no positive proof");
    Fixture value;
    result(value.ledger,Result::Pending,"arming does not prove exclusion");
    value.simple(); value.cull(); value.cull(); value.main();
    result(value.ledger,Result::Pending,"material pass zero seal alone cannot pass");
    value.body(); value.alpha(); value.alpha();
    result(value.ledger,Result::Pending,"collector completion still requires retired final");
    value.finish();
    result(value.ledger,Result::Pass,"two actual alpha phases and two stock cull hooks pass");
    const auto& s=value.ledger.snapshot();
    check(s.mainSealed&&s.finalObserved&&s.finalComplete&&s.finalRetired,"source/main/final stages are explicit");
    check(s.collectorBegins==std::array<std::uint64_t,3>{{1,2,1}}&&
        s.collectorEnds==s.collectorBegins&&s.collectorCompletions==s.collectorBegins,
        "all paired collector counts remain auditable");
    check(s.targetRouteMask==7&&s.targetRouteVisits==std::array<std::uint64_t,3>{{1,1,2}},"each alpha phase has its own natural target route");
    check(s.rootCullMask==1&&s.rootCullVisits[0]==2&&s.rootCullVisits[1]==0,"owned root suppression is positive and bounded");
    check(s.targetBillboards==1&&s.targetDepthBillboards==1,"exact one target depth billboard retained");
    check(s.foreignSimpleCandidates==1&&s.targetSimpleCandidates==0,"unrelated simple geometry is not conflated with target leakage");
    check(s.diagnostic[0]==0,"successful ledger has no retained failure diagnostic");
    Fixture single; single.observe(); single.finish();
    result(single.ledger,Result::Pass,"one actual alpha phase also passes");
    for(auto state:{Result::Pending,Result::Pass,Result::Fail,Result::Unavailable})
        check(std::strlen(impostorWorldExclusionResultName(state))>0,"every result serializes to a stable name");
}
void foreignGeometry()
{
    Fixture value; value.simple(); value.main();
    value.collector(Collector::Body,true);
    for(auto family:{Family::Rigid,Family::Body,Family::Cloth})
        check(value.ledger.noteNativeAvatarCandidate(value.frame,99,family),"unrelated native avatars remain allowed and counted");
    check(value.ledger.noteBodyRoute(value.frame,99,Route::Body,false),"foreign ordinary body route does not require impostor classification");
    check(value.ledger.noteBodyRoute(value.frame,value.source.avatarCookie,Route::Rigid,true),"owned rigid naturally suppressed");
    check(value.ledger.noteBodyRoute(value.frame,value.source.avatarCookie,Route::Body,true),"owned body naturally suppressed");
    value.collector(Collector::Body,false);
    value.collector(Collector::Alpha,true);
    check(value.ledger.noteNativeAvatarCandidate(value.frame,99,Family::Alpha),"foreign alpha candidate counted without false failure");
    check(value.ledger.noteBodyRoute(value.frame,value.source.avatarCookie,Route::Alpha,true),"owned alpha naturally suppressed");
    value.collector(Collector::Alpha,false);
    check(value.ledger.noteAttachmentCull(value.frame,99,999,999,false),"foreign attachment cull is ignored even when unrelated root is unsuppressed");
    value.cull(); value.finish();
    result(value.ledger,Result::Pass,"foreign avatars and attachment roots do not falsely fail exact target proof");
    check(value.ledger.snapshot().foreignAvatarCandidates==std::array<std::uint64_t,4>{{1,1,1,1}},"all four foreign candidate families counted");
    check(value.ledger.snapshot().foreignRouteVisits==1&&value.ledger.snapshot().foreignAttachmentCullVisits==1,"foreign route and cull counters retained");
}
void leaks()
{
    for(auto family:{Family::Rigid,Family::Body,Family::Cloth,Family::Alpha}) {
        Fixture value; value.main();
        value.collector(family==Family::Alpha?Collector::Alpha:Collector::Body,true);
        check(!value.ledger.noteNativeAvatarCandidate(value.frame,value.source.avatarCookie,family),"each target native family is independently rejected");
        result(value.ledger,Result::Fail,"target native geometry candidate fails even after main billboard seal");
        check(value.ledger.snapshot().targetAvatarCandidates[static_cast<unsigned>(family)]==1,"leaking target candidate is retained in report");
        const auto first=value.ledger.snapshot().diagnostic;
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"later final cannot rehabilitate target geometry leakage");
        check(value.ledger.snapshot().diagnostic==first,"first failure diagnostic retained");
    }
    Fixture simple; simple.collector(Collector::Simple,true);
    check(!simple.ledger.noteSimpleCandidate(simple.frame,true),"target or overlapping attachment geometry is a leak");
    result(simple.ledger,Result::Fail,"simple attachment candidate independently fails");
    check(simple.ledger.snapshot().targetSimpleCandidates==1,"simple leak counter retained");
    for(unsigned route=0;route<3;++route) {
        Fixture value; value.collector(route==2?Collector::Alpha:Collector::Body,true);
        check(!value.ledger.noteBodyRoute(value.frame,value.source.avatarCookie,static_cast<Route>(route),false),"target route must have actual natural impostor classification");
        result(value.ledger,Result::Fail,"forced or non-impostor target route is contradictory");
    }
    for(unsigned changed=0;changed<3;++changed) {
        Fixture value;
        check(!value.ledger.noteAttachmentCull(value.frame,value.source.avatarCookie,
            changed==0?52:value.roots[0],changed==1?62:value.bridges[0],changed!=2),
            "wrong root, recycled bridge, and unsuppressed attachment independently reject");
        result(value.ledger,Result::Fail,"target attachment ownership and suppression remain exact");
    }
}
void missingEvidence()
{
    for(unsigned domain=0;domain<3;++domain) {
        Fixture value; value.cull(); value.main();
        if(domain!=0)value.body(); if(domain!=1)value.alpha(); if(domain!=2)value.simple();
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"unobserved collector cannot be certified from zero target counts");
        result(value.ledger,Result::Unavailable,"every collection domain is mandatory positive evidence");
    }
    for(unsigned route=0;route<3;++route) {
        Fixture value; value.simple(); value.cull(); value.main(); value.body(route); value.alpha(route);
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"missing natural body route cannot pass");
        result(value.ledger,Result::Unavailable,"all rigid/body/alpha suppression routes mandatory");
    }
    Fixture cull; cull.simple(); cull.main(); cull.body(); cull.alpha();
    check(!cull.ledger.finishFinal(cull.frame,cull.source,true,true,true),"zero root-cull observations cannot prove attachment exclusion");
    result(cull.ledger,Result::Unavailable,"exact root positive cull required");
    Fixture open; open.observe(); open.collector(Collector::Alpha,true);
    check(!open.ledger.finishFinal(open.frame,open.source,true,true,true),"in-progress second alpha collector cannot pass");
    result(open.ledger,Result::Unavailable,"unclosed collector fails closed");
    Fixture second; second.observe(); second.alpha(2);
    check(!second.ledger.finishFinal(second.frame,second.source,true,true,true),"each observed alpha phase requires its own natural target route");
    result(second.ledger,Result::Unavailable,"first alpha phase cannot stand in for later unobserved route");
    Fixture incomplete; incomplete.simple(); incomplete.cull(); incomplete.main(); incomplete.body();
    incomplete.collector(Collector::Alpha,true);
    check(!incomplete.ledger.observeCollector(incomplete.frame,Collector::Alpha,false,false),"collector failure records unavailable proof");
    check(!incomplete.ledger.finishFinal(incomplete.frame,incomplete.source,true,true,true),"unsuccessful collector completion never becomes pass");
    result(incomplete.ledger,Result::Unavailable,"exceptional collector path is unavailable");
    Fixture noMain; noMain.simple(); noMain.cull(); noMain.body(); noMain.alpha();
    check(!noMain.ledger.finishFinal(noMain.frame,noMain.source,true,true,true),"complete collectors cannot replace actual material consumer");
    result(noMain.ledger,Result::Unavailable,"missing main consumer remains unmeasured");
}
void identities()
{
    const auto source=sourceKey();
    const auto maximum=(std::numeric_limits<std::uint64_t>::max)();
    for(auto frame:{std::uint64_t(0),std::uint64_t(99),std::uint64_t(100),maximum}) {
        ImpostorWorldExclusionLedger value;
        check(!value.arm(source,frame,{{51,0}},{{61,0}}),"main frame must be valid and strictly newer than source");
        result(value,Result::Unavailable,"invalid ready/main frame cannot arm");
    }
    for(unsigned changed=0;changed<10;++changed) {
        auto key=source;
        if(changed==0)key.identity.avatar=0;
        if(changed==1)key.identity.generation=maximum;
        if(changed==2)key.sourceFrame=0;
        if(changed==3)key.avatarCookie=0;
        if(changed==4)key.metadata.rootCount=2;
        if(changed==5)key.metadata.rootFaces[1]=1;
        if(changed==6)key.metadata.meshRoots=0;
        if(changed==7)key.width=513;
        if(changed==8)key.height=0;
        if(changed==9)key.preserveDepth=false;
        ImpostorWorldExclusionLedger value;
        check(!value.arm(key,101,{{51,0}},{{61,0}}),"invalid source policy cannot enter diagnostic proof");
        result(value,Result::Unavailable,"invalid metadata or key is unavailable");
    }
    for(unsigned changed=0;changed<6;++changed) {
        auto roots=std::array<std::uintptr_t,2>{{51,0}},bridges=std::array<std::uintptr_t,2>{{61,0}};
        if(changed==0)roots[0]=0;
        if(changed==1)bridges[0]=0;
        if(changed==2)roots[0]=(std::numeric_limits<std::uintptr_t>::max)();
        if(changed==3)bridges[0]=(std::numeric_limits<std::uintptr_t>::max)();
        if(changed==4)roots[1]=52;
        if(changed==5)bridges[1]=62;
        ImpostorWorldExclusionLedger value;
        check(!value.arm(source,101,roots,bridges),"owned root and bridge lifetimes must be exact with zero unused slots");
        result(value,Result::Unavailable,"unbound root cookies cannot certify exclusion");
    }
    for(bool final:{false,true}) for(unsigned changed=0;changed<11;++changed) {
        Fixture value; auto key=value.source;
        if(changed==0)++key.identity.avatar;
        if(changed==1)++key.identity.resource;
        if(changed==2)++key.identity.generation;
        if(changed==3)++key.identity.backend;
        if(changed==4)++key.sourceFrame;
        if(changed==5)++key.avatarCookie;
        if(changed==6)--key.width;
        if(changed==7)--key.height;
        if(changed==8)key.metadata.rootFaces[0]=1;
        if(changed==9)key.metadata.geometry.indices=key.metadata.geometry.meshIndices=198;
        if(changed==10)key.preserveDepth=false;
        if(final) {value.observe(); check(!value.ledger.finishFinal(value.frame,key,true,true,true),"foreign final source is rejected");}
        else check(!value.ledger.sealMain(value.frame,key,1,1,true,true,true),"foreign material consumer source is rejected");
        result(value.ledger,Result::Fail,"each source binding component remains immutable across consumers");
    }
    for(auto frame:{std::uint64_t(0),std::uint64_t(100),std::uint64_t(102),maximum}) {
        Fixture value;
        check(!value.ledger.observeCollector(frame,Collector::Simple,true),"every event must use the exact admitted main frame");
        result(value.ledger,Result::Fail,"stale or future event cannot slide observation into another frame");
    }
}
void retirementAndFinal()
{
    for(unsigned flag=0;flag<5;++flag) {
        Fixture value;
        const auto billboards=flag==0?0u:1u,depth=flag==1?0u:1u;
        check(!value.ledger.sealMain(value.frame,value.source,billboards,depth,flag!=2,flag!=3,flag!=4),"every main consumer positive proof is independently necessary");
        result(value.ledger,flag==4?Result::Fail:Result::Unavailable,"unretired or missing billboard is unavailable; changed attachment is contradictory");
    }
    for(auto count:{std::size_t(2),(std::numeric_limits<std::size_t>::max)()}) for(bool depth:{false,true}) {
        Fixture value;
        check(!value.ledger.sealMain(value.frame,value.source,depth?1:count,depth?count:1,true,true,true),"multiple target draws reject without wrapping count");
        result(value.ledger,Result::Fail,"exactly one target billboard in each depth mode required");
    }
    for(unsigned flag=0;flag<4;++flag) {
        Fixture value; value.observe();
        check(!value.ledger.finishFinal(value.frame,value.source,flag!=0,flag!=1,flag!=2,flag==3),"final completion, retirement, unchanged roots and native-only final required");
        result(value.ledger,flag<2?Result::Unavailable:Result::Fail,"missing final proof never passes and hybrid/census contradictions fail");
    }
    Fixture missing; check(!missing.ledger.sealMain(missing.frame,missing.source,0,0,true,true,true),"missing consumer proof saved");
    missing.simple(); missing.cull(); missing.body(); missing.alpha();
    check(!missing.ledger.finishFinal(missing.frame,missing.source,true,true,true),"later completed final cannot recover earlier unobserved billboard");
    result(missing.ledger,Result::Unavailable,"missing main proof is monotonic unavailable");
}
void duplicateAndSequence()
{
    Fixture rearm;
    check(!rearm.ledger.arm(rearm.source,rearm.frame,rearm.roots,rearm.bridges),"ledger cannot silently rearm or reset counters");
    result(rearm.ledger,Result::Fail,"duplicate arm is contradictory");
    for(auto domain:{Collector::Body,Collector::Alpha,Collector::Simple}) {
        Fixture end;
        check(!end.ledger.observeCollector(end.frame,domain,false),"collector end cannot invent begin");
        result(end.ledger,Result::Fail,"unpaired end fails");
        Fixture begin; begin.collector(domain,true);
        check(!begin.ledger.observeCollector(begin.frame,domain,true),"collector cannot begin twice while open");
        result(begin.ledger,Result::Fail,"duplicate begin fails");
    }
    Fixture third; third.alpha(); third.alpha();
    check(!third.ledger.observeCollector(third.frame,Collector::Alpha,true),"third alpha phase exceeds actual hook budget");
    result(third.ledger,Result::Fail,"alpha event counter is bounded before increment");
    Fixture cull; for(unsigned visit=0;visit<64;++visit)cull.cull();
    check(cull.ledger.snapshot().rootCullVisits[0]==64,"repeated exact stock traversal remains observable within diagnostic budget");
    check(!cull.ledger.noteAttachmentCull(cull.frame,cull.source.avatarCookie,cull.roots[0],cull.bridges[0],true),"excessive root cull traversal is bounded before count can roll over");
    result(cull.ledger,Result::Fail,"attachment cull count cannot roll forward indefinitely");
    Fixture duplicate; duplicate.collector(Collector::Body,true);
    check(duplicate.ledger.noteBodyRoute(duplicate.frame,duplicate.source.avatarCookie,Route::Rigid,true),"first target route records");
    check(!duplicate.ledger.noteBodyRoute(duplicate.frame,duplicate.source.avatarCookie,Route::Rigid,true),"duplicate route within same phase rejected");
    result(duplicate.ledger,Result::Fail,"duplicate target route is not additional positive evidence");
    Fixture seal; seal.main();
    check(!seal.ledger.sealMain(seal.frame,seal.source,1,1,true,true,true),"material consumer may seal once only");
    result(seal.ledger,Result::Fail,"duplicate main consumer rejected");
    Fixture final; final.observe(); final.finish();
    check(!final.ledger.finishFinal(final.frame,final.source,true,true,true),"final completion cannot be reused");
    result(final.ledger,Result::Fail,"duplicate final invalidates prior pass");
    Fixture late; late.observe(); late.finish();
    check(!late.ledger.noteAttachmentCull(late.frame,late.source.avatarCookie,late.roots[0],late.bridges[0],true),"post-final event cannot extend or reuse sealed proof");
    result(late.ledger,Result::Fail,"late evidence invalidates completed observation");
    for(unsigned event=0;event<3;++event) {
        Fixture value;
        if(event==0)check(!value.ledger.noteBodyRoute(value.frame,value.source.avatarCookie,Route::Body,true),"route outside collector rejected");
        if(event==1)check(!value.ledger.noteNativeAvatarCandidate(value.frame,99,Family::Body),"foreign candidate still requires active collection witness");
        if(event==2)check(!value.ledger.noteSimpleCandidate(value.frame,false),"simple candidate outside collector rejected");
        result(value.ledger,Result::Fail,"unpaired candidate observation cannot certify a phase");
    }
    Fixture unknown;
    check(!unknown.ledger.observeCollector(unknown.frame,static_cast<Collector>(99),true),"unknown collector enum rejected before indexing");
    result(unknown.ledger,Result::Fail,"invalid domain cannot access counter storage");
    ImpostorWorldExclusionLedger unarmed;
    check(!unarmed.finishFinal(101,sourceKey(),true,true,true),"unarmed final cannot certify absence");
    result(unarmed,Result::Unavailable,"unarmed evidence is unavailable");
}
void maskExclusion()
{
    Fixture exact(true); exact.observe(); exact.collector(Collector::AlphaMask,true);
    check(exact.ledger.noteMaskCandidate(exact.frame,false),"foreign alpha-mask candidate remains allowed and witnessed");
    exact.collector(Collector::AlphaMask,false); exact.finish();
    result(exact.ledger,Result::Pass,"all old proofs plus exact mask collector certify bounded v2 exclusion");
    const auto& snapshot=exact.ledger.snapshot();
    check(snapshot.maskCollectorBegins==1&&snapshot.maskCollectorEnds==1&&snapshot.maskCollectorCompletions==1&&
        !snapshot.maskCollectorOpen&&snapshot.targetMaskCandidates==0&&snapshot.foreignMaskCandidates==1,
        "mask collector/candidates are independent of original three collectors");
    for(unsigned missing=0;missing<3;++missing) {
        Fixture value(true); value.observe();
        if(missing!=0)value.collector(Collector::AlphaMask,true);
        if(missing==2)check(!value.ledger.observeCollector(value.frame,Collector::AlphaMask,false,false),"unsuccessful mask completion is unavailable");
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"zero candidates cannot stand in for missing/open/failed mask collector");
        result(value.ledger,Result::Unavailable,"mask proof is positive and mandatory");
    }
    Fixture leak(true); leak.collector(Collector::AlphaMask,true);
    check(!leak.ledger.noteMaskCandidate(leak.frame,true),"target or overlapping mask geometry is a leak");
    result(leak.ledger,Result::Fail,"mask candidate leakage independently fails v2");
    check(leak.ledger.snapshot().targetMaskCandidates==1,"target mask leak counter remains observable");
    Fixture outside(true);
    check(!outside.ledger.noteMaskCandidate(outside.frame,false),"foreign mask candidate still requires actual collector");
    result(outside.ledger,Result::Fail,"unpaired mask candidate cannot certify collection");
    Fixture duplicate(true); duplicate.collector(Collector::AlphaMask,true);
    check(!duplicate.ledger.observeCollector(duplicate.frame,Collector::AlphaMask,true),"mask collector duplicate begin rejects");
    Fixture twice(true); twice.collector(Collector::AlphaMask,true); twice.collector(Collector::AlphaMask,false);
    check(!twice.ledger.observeCollector(twice.frame,Collector::AlphaMask,true),"mask collector cannot invent a second source phase");
    Fixture unpaired(true);
    check(!unpaired.ledger.observeCollector(unpaired.frame,Collector::AlphaMask,false),"mask end cannot invent begin");
    Fixture opaque;
    check(!opaque.ledger.observeCollector(opaque.frame,Collector::AlphaMask,true),"new family cannot silently modify opaque v1 ledger");
    for(bool final:{false,true}) for(unsigned field=0;field<4;++field) {
        Fixture value(true); auto changed=value.source;
        if(field==0)changed.attachmentAlphaMask=false;
        if(field==1)changed.alphaMaskAttachmentDrawMask=0;
        if(field==2)changed.alphaMaskAttachmentDraws=0;
        if(field==3)changed.alphaMaskAttachmentCutoffs[0]=.25f;
        if(final) {value.observe(); value.collector(Collector::AlphaMask,true);value.collector(Collector::AlphaMask,false);
            check(!value.ledger.finishFinal(value.frame,changed,true,true,true),"final cannot change admitted mask family or cutoff");}
        else check(!value.ledger.sealMain(value.frame,changed,1,1,true,true,true),"main cannot change admitted mask family or cutoff");
        result(value.ledger,Result::Fail,"mask source identity is immutable across consumers");
    }
    for(unsigned omitted=0;omitted<3;++omitted) {
        Fixture value(true); value.cull();value.main();
        if(omitted!=0)value.simple();if(omitted!=1)value.body();if(omitted!=2)value.alpha();
        value.collector(Collector::AlphaMask,true);value.collector(Collector::AlphaMask,false);
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"mask proof cannot replace an old collection domain");
        result(value.ledger,Result::Unavailable,"v2 retains every original collection proof");
    }
}
void twoMaskRootExclusion()
{
    Fixture both(true,true);both.observe();both.collector(Collector::AlphaMask,true);both.collector(Collector::AlphaMask,false);
    check(both.ledger.noteAttachmentCull(both.frame,both.source.avatarCookie,both.roots[1],both.bridges[1],true),"second owned root has independent natural cull witness");
    both.finish();result(both.ledger,Result::Pass,"two exact naturally suppressed mask mesh roots pass v3 ledger");
    check(both.ledger.snapshot().rootCullMask==3&&both.ledger.snapshot().rootCullVisits==std::array<std::uint64_t,2>{{1,1}},"both root slots remain separately observable");
    for(unsigned missing=0;missing<2;++missing) {
        Fixture value(true,true);value.simple();value.main();value.body();value.alpha();
        value.collector(Collector::AlphaMask,true);value.collector(Collector::AlphaMask,false);
        const auto owned=missing?0u:1u;
        check(value.ledger.noteAttachmentCull(value.frame,value.source.avatarCookie,value.roots[owned],value.bridges[owned],true),"one root is individually witnessed");
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"one root witness cannot substitute missing other root");
        result(value.ledger,Result::Unavailable,"every v3 root requires its own natural suppression");
    }
    for(unsigned wrong=0;wrong<4;++wrong) {
        auto source=both.source;auto roots=both.roots,bridges=both.bridges;
        if(wrong==0)roots[1]=roots[0];if(wrong==1)bridges[1]=bridges[0];
        if(wrong==2)roots[1]=0;if(wrong==3)bridges[1]=0;
        ImpostorWorldExclusionLedger ledger;
        check(!ledger.arm(source,101,roots,bridges),"duplicate or missing per-root lifetime cannot arm two-root ownership");
        result(ledger,Result::Unavailable,"per-root bridge and root ownership is mandatory");
    }
    for(unsigned wrong=0;wrong<4;++wrong) {
        Fixture value(true,true);
        check(!value.ledger.noteAttachmentCull(value.frame,value.source.avatarCookie,
            wrong==0?53:wrong==1?value.roots[0]:value.roots[1],
            wrong==1?value.bridges[1]:wrong==2?value.bridges[0]:value.bridges[1],wrong!=3),
            "foreign root, cross-root bridge and unsuppressed second root fail exact ownership");
        result(value.ledger,Result::Fail,"foreign root cannot be accepted by aggregate cull count");
    }
    Fixture foreign(true,true);foreign.observe();foreign.collector(Collector::AlphaMask,true);foreign.collector(Collector::AlphaMask,false);
    check(foreign.ledger.noteAttachmentCull(foreign.frame,99,999,999,false),"unrelated avatar root remains unrelated v3 evidence");
    check(foreign.ledger.noteAttachmentCull(foreign.frame,foreign.source.avatarCookie,foreign.roots[1],foreign.bridges[1],true),"owned second root remains mandatory after foreign visit");
    foreign.finish();result(foreign.ledger,Result::Pass,"foreign root cannot change exact two-root exclusion verdict");
    for(unsigned field=0;field<3;++field) {
        Fixture value(true,true);auto changed=value.source;
        if(field==0)std::swap(changed.metadata.rootFaces[0],changed.metadata.rootFaces[1]);
        if(field==1)std::swap(changed.alphaMaskAttachmentCutoffs[0],changed.alphaMaskAttachmentCutoffs[1]);
        if(field==2)changed.attachmentAlphaMask=false;
        check(!value.ledger.sealMain(value.frame,changed,1,1,true,true,true),"two-root main cannot exchange root census/cutoff/family ownership");
        result(value.ledger,Result::Fail,"per-root source ownership is immutable through main consumption");
    }
}
void planarMaskExclusion()
{
    for(bool twoRoots:{false,true}) {
        Fixture value(true,twoRoots,true);value.observe();
        value.collector(Collector::AlphaMask,true);value.collector(Collector::AlphaMask,false);
        if(twoRoots)check(value.ledger.noteAttachmentCull(value.frame,value.source.avatarCookie,value.roots[1],value.bridges[1],true),"second planar mask root positively suppressed");
        value.finish();result(value.ledger,Result::Pass,"separate planar mask profile requires complete original exclusion evidence");
        check(value.ledger.snapshot().targetBillboards==1&&value.ledger.snapshot().targetDepthBillboards==0,"planar witness explicitly reports one billboard and zero depth billboards");
        Fixture wrongDepth(true,twoRoots,true);
        check(!wrongDepth.ledger.sealMain(wrongDepth.frame,wrongDepth.source,1,1,true,true,true),"planar source cannot silently accept a depth billboard");
        result(wrongDepth.ledger,Result::Fail,"cross-mode consumer is contradictory");
        Fixture missing(true,twoRoots,true);
        check(!missing.ledger.sealMain(missing.frame,missing.source,0,0,true,true,true),"zero planar and depth counts do not certify a consumer");
        result(missing.ledger,Result::Unavailable,"positive planar billboard remains mandatory");
        for(unsigned field=0;field<2;++field) for(bool final:{false,true}) {
            Fixture mismatch(true,twoRoots,true);auto changed=mismatch.source;
            if(field==0) {changed.planarWorldMask=false;changed.preserveDepth=true;}
            else changed.planarWorldMask=false;
            if(final) {
                mismatch.observe();mismatch.collector(Collector::AlphaMask,true);mismatch.collector(Collector::AlphaMask,false);
                if(twoRoots)check(mismatch.ledger.noteAttachmentCull(mismatch.frame,mismatch.source.avatarCookie,mismatch.roots[1],mismatch.bridges[1],true),"cross-mode final test retains second root proof");
                check(!mismatch.ledger.finishFinal(mismatch.frame,changed,true,true,true),"planar final cannot replace exact admitted consumer mode");
            }
            else check(!mismatch.ledger.sealMain(mismatch.frame,changed,1,0,true,true,true),"planar main cannot replace exact admitted source mode");
            result(mismatch.ledger,Result::Fail,"mode remains immutable through main and final");
        }
        Fixture noMaskProof(true,twoRoots,true);noMaskProof.observe();
        if(twoRoots)check(noMaskProof.ledger.noteAttachmentCull(noMaskProof.frame,noMaskProof.source.avatarCookie,noMaskProof.roots[1],noMaskProof.bridges[1],true),"missing-mask test still observes both owned roots");
        check(!noMaskProof.ledger.finishFinal(noMaskProof.frame,noMaskProof.source,true,true,true),"planar mode cannot replace mask collector proof with zero candidates");
        result(noMaskProof.ledger,Result::Unavailable,"planar mask collector mandatory");
        Fixture leak(true,twoRoots,true);leak.collector(Collector::AlphaMask,true);
        check(!leak.ledger.noteMaskCandidate(leak.frame,true),"planar target mask candidate still leaks native geometry");
        result(leak.ledger,Result::Fail,"planar admission never weakens native candidate exclusion");
    }
    auto opaque=sourceKey();opaque.planarWorldMask=true;opaque.preserveDepth=false;
    ImpostorWorldExclusionLedger forbidden;
    check(!forbidden.arm(opaque,101,{{51,0}},{{61,0}}),"opaque v1 source cannot migrate to new planar mask profile");
    result(forbidden,Result::Unavailable,"new planar profile is mask-only");
}
void mixedWorldExclusion()
{
    for(bool planar:{false,true}) {
        Fixture value(false,true,planar,true);value.observe();
        value.collector(Collector::AlphaMask,true);
        check(value.ledger.noteMaskCandidate(value.frame,false),"unrelated mixed-scene MASK candidate remains observable");
        value.collector(Collector::AlphaMask,false);
        check(value.ledger.noteAttachmentCull(value.frame,value.source.avatarCookie,value.roots[1],value.bridges[1],true),"mixed MASK root requires separate natural cull ownership");
        value.finish();result(value.ledger,Result::Pass,"explicit mixed source retains all SIMPLE, MASK and avatar exclusion proofs");
        check(value.ledger.snapshot().targetBillboards==1&&value.ledger.snapshot().targetDepthBillboards==(planar?0u:1u),"mixed consumer depth count matches actual admitted mode");
        for(unsigned omitted=0;omitted<2;++omitted) {
            Fixture missing(false,true,planar,true);missing.cull();missing.main();missing.body();missing.alpha();
            check(missing.ledger.noteAttachmentCull(missing.frame,missing.source.avatarCookie,missing.roots[1],missing.bridges[1],true),"collector omission still retains both root culls");
            if(omitted!=0)missing.simple();
            if(omitted!=1){missing.collector(Collector::AlphaMask,true);missing.collector(Collector::AlphaMask,false);}
            check(!missing.ledger.finishFinal(missing.frame,missing.source,true,true,true),"one family collector cannot certify the other from zero leaks");
            result(missing.ledger,Result::Unavailable,"both mixed family collectors positively required");
        }
        for(bool mask:{false,true}) {
            Fixture leak(false,true,planar,true);leak.collector(mask?Collector::AlphaMask:Collector::Simple,true);
            check(!(mask?leak.ledger.noteMaskCandidate(leak.frame,true):leak.ledger.noteSimpleCandidate(leak.frame,true)),"either mixed target family geometry leaks independently");
            result(leak.ledger,Result::Fail,"mixed root families do not weaken candidate exclusion");
        }
        for(unsigned field=0;field<3;++field) {
            Fixture changed(false,true,planar,true);auto key=changed.source;
            if(field==0)std::swap(key.mixedRootAlphaMask[0],key.mixedRootAlphaMask[1]);
            if(field==1)key.preserveDepth=!key.preserveDepth;
            if(field==2)key.mixedWorldAttachments=false;
            check(!changed.ledger.sealMain(changed.frame,key,1,planar?0:1,true,true,true),"main cannot substitute different mixed family, mode or profile");
            result(changed.ledger,Result::Fail,"mixed source identity remains immutable");
        }
    }
}
void indexedAttachmentExclusion()
{
    for(bool mask:{false,true}) {
        Fixture exact(mask,false,false,false,true);exact.observe();
        if(mask){exact.collector(Collector::AlphaMask,true);exact.collector(Collector::AlphaMask,false);}
        exact.finish();result(exact.ledger,Result::Pass,"indexed source retains all physical natural-impostor exclusion proofs");
        const auto& snapshot=exact.ledger.snapshot();
        check(snapshot.source.metadata.geometry.draws==1&&snapshot.source.nativeAttachmentRuns==3&&
            snapshot.rootCullVisits[0]==1&&snapshot.targetBillboards==1&&snapshot.targetDepthBillboards==1,
            "one physical indexed root and one depth billboard do not become three native-run exclusion witnesses");
        for(unsigned omitted=0;omitted<(mask?4u:3u);++omitted) {
            Fixture missing(mask,false,false,false,true);missing.cull();missing.main();
            if(omitted!=0)missing.simple();if(omitted!=1)missing.body();if(omitted!=2)missing.alpha();
            if(mask&&omitted!=3){missing.collector(Collector::AlphaMask,true);missing.collector(Collector::AlphaMask,false);}
            check(!missing.ledger.finishFinal(missing.frame,missing.source,true,true,true),"zero indexed candidates cannot replace any required physical collector phase");
            result(missing.ledger,Result::Unavailable,"indexed lowering cannot supply missing SIMPLE/MASK/avatar collection evidence");
        }
        for(bool final:{false,true}) for(unsigned field=0;field<6;++field) {
            Fixture value(mask,false,false,false,true);auto changed=value.source;
            if(field==0)changed.preserveDepth=false;
            if(field==1) {
                changed.nativeAttachmentRuns=2;
                if(mask){changed.nativeAlphaMaskRunMask=3;changed.nativeAlphaMaskRunCutoffs[2]=0.f;}
            }
            if(field==2)changed.nativeAlphaMaskRunMask^=1;
            if(field==3)changed.nativeAlphaMaskRunCutoffs[1]=.25f;
            if(field==4) {
                changed.indexedAttachment=false;changed.nativeAttachmentRuns=0;
                changed.nativeAlphaMaskRunMask=0;changed.nativeAlphaMaskRunCutoffs.fill(0.f);
            }
            if(field==5)changed.nativeAlphaMaskRunCutoffs[7]=-0.f;
            if(final) {
                value.observe();if(mask){value.collector(Collector::AlphaMask,true);value.collector(Collector::AlphaMask,false);}
                check(!value.ledger.finishFinal(value.frame,changed,true,true,true),"final cannot substitute mode/profile/native-run/cutoff evidence from another retired indexed source");
            } else check(!value.ledger.sealMain(value.frame,changed,1,1,true,true,true),"main cannot substitute mode/profile/native-run/cutoff evidence from another retired indexed source");
            result(value.ledger,Result::Fail,"full indexed source key remains immutable through physical main and final consumers");
        }
        Fixture leak(mask,false,false,false,true);leak.collector(Collector::Simple,true);
        check(!leak.ledger.noteSimpleCandidate(leak.frame,true),"indexed target or overlapping SIMPLE candidate remains an immediate leak");
        result(leak.ledger,Result::Fail,"indexed admission never permits physical target geometry into native SIMPLE collection");
    }
    Fixture maskLeak(true,false,false,false,true);maskLeak.collector(Collector::AlphaMask,true);
    check(!maskLeak.ledger.noteMaskCandidate(maskLeak.frame,true),"indexed target MASK candidate remains independently forbidden");
    result(maskLeak.ledger,Result::Fail,"native run count cannot hide physical MASK leakage");
    Fixture physicalThree;
    auto source=physicalThree.source;source.indexedAttachment=true;source.nativeAttachmentRuns=3;
    source.metadata.rootFaces[0]=3;
    source.metadata.geometry.draws=source.metadata.geometry.meshDraws=3;
    ImpostorWorldExclusionLedger forbidden;
    check(!forbidden.arm(source,101,{{51,0}},{{61,0}}),"native runs mislabeled as physical callbacks cannot arm indexed ledger");
    result(forbidden,Result::Unavailable,"new indexed profile requires exactly one physical draw");
}
void otherPrimDepthExclusion()
{
    Fixture exact(false,false,false,false,false,true);exact.observe();exact.finish();
    result(exact.ledger,Result::Pass,"explicit OTHER prim profile retains all original natural exclusion and retirement requirements");
    check(!exact.ledger.snapshot().fullSceneParityAccepted,"prim key never promotes exclusion to final image parity");
    for(unsigned mutation=0;mutation<7;++mutation)for(bool final:{false,true}) {
        Fixture value(false,false,false,false,false,true);auto changed=value.source;
        switch(mutation) {
        case 0:changed.explicitOtherPerFacePrimDepth=false;break;case 1:changed.sourceRasterMode=1;break;
        case 2:changed.metadata.meshRoots=1;break;case 3:changed.preserveDepth=false;break;
        case 4:changed.identity.generation++;break;case 5:changed.sourceFrame++;break;default:changed.avatarCookie++;break;
        }
        if(final){value.observe();check(!value.ledger.finishFinal(value.frame,changed,true,true,true),"prim final must retain exact full source key");}
        else check(!value.ledger.sealMain(value.frame,changed,1,1,true,true,true),"prim main cannot exchange source role, raster or identity");
        result(value.ledger,Result::Fail,"key mismatch is a hard failure for the additive prim profile");
    }
    Fixture leak(false,false,false,false,false,true);leak.collector(Collector::Simple,true);
    check(!leak.ledger.noteSimpleCandidate(leak.frame,true),"target or overlapping prim geometry remains forbidden");
    result(leak.ledger,Result::Fail,"per-face permission never excuses target candidate leakage");
    for(unsigned missing=0;missing<3;++missing) {
        Fixture value(false,false,false,false,false,true);value.cull();value.main();
        if(missing!=0)value.simple();if(missing!=1)value.body();if(missing!=2)value.alpha();
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"prim cannot infer an unobserved collector from zero target counts");
        result(value.ledger,Result::Unavailable,"all original collector proofs remain required");
    }
    for(unsigned missing=0;missing<2;++missing) {
        Fixture value(false,false,false,false,false,true);
        check(!value.ledger.sealMain(value.frame,value.source,1,1,missing!=0,missing!=1,true),"both source and consumer must retire for prim main");
        result(value.ledger,Result::Unavailable,"a unique prim billboard does not infer retirement");
    }
}
void otherTwoPrimMode3DepthExclusion()
{
    const auto make=[](){return Fixture(false,false,false,false,false,false,false,false,false,1,false,1,true);};
    const auto observe=[](Fixture& value){value.simple();value.cull();
        check(value.ledger.noteAttachmentCull(value.frame,value.source.avatarCookie,value.roots[1],value.bridges[1],true),
            "second owned prim root supplies its own natural cull evidence");value.main();value.body();value.alpha();};
    auto exact=make();observe(exact);exact.finish();result(exact.ledger,Result::Pass,"two-root depth3 requires both culls and all original positive routes");
    check(exact.ledger.snapshot().rootCullMask==3&&exact.ledger.snapshot().rootCullVisits==std::array<std::uint64_t,2>{{1,1}},
        "both SIMPLE roots counted independently");
    for(unsigned missing=0;missing<2;++missing) {
        auto value=make();value.simple();
        check(value.ledger.noteAttachmentCull(value.frame,value.source.avatarCookie,value.roots[1-missing],value.bridges[1-missing],true),
            "only the other root was observed");value.main();value.body();value.alpha();
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"one root cannot stand in for the missing root cull");
        result(value.ledger,Result::Unavailable,"missing root evidence stays unavailable");
    }
    for(unsigned mutation=0;mutation<9;++mutation)for(bool final:{false,true}) {
        auto value=make();auto changed=value.source;
        switch(mutation) {
        case 0:changed.sourceRasterMode=1;break;case 1:changed.preserveDepth=false;break;
        case 2:changed.metadata.rootCount=1;changed.metadata.rootFaces[1]=0;changed.metadata.geometry={2,12,48,0,0,0};break;
        case 3:changed.metadata.rootFaces[1]=3;break;case 4:changed.identity.generation++;break;
        case 5:changed.sourceFrame++;break;case 6:changed.avatarCookie++;break;
        case 7:changed.explicitOtherPerFacePrimMaskDepth=true;break;default:changed.metadata.geometry.meshDraws=1;break;
        }
        if(final){observe(value);check(!value.ledger.finishFinal(value.frame,changed,true,true,true),"two-root final retains exact full source key");}
        else check(!value.ledger.sealMain(value.frame,changed,1,1,true,true,true),"two-root main retains exact full source key");
        result(value.ledger,Result::Fail,"two-root source mismatch remains hard failure");
    }
    for(unsigned which=0;which<2;++which){auto value=make();value.simple();value.cull();
        check(!value.ledger.noteAttachmentCull(value.frame,value.source.avatarCookie,which?value.roots[1]:value.roots[0],
            which?value.bridges[0]:value.bridges[1],true),"cross-root bridge association cannot supply either cull");
        result(value.ledger,Result::Fail,"root and bridge ownership stay paired");}
}
void otherPrimMode1DepthExclusion()
{
    Fixture exact(false,false,false,false,false,true,false,true);exact.observe();exact.finish();
    result(exact.ledger,Result::Pass,"actual mode1 SIMPLE prim has one retired depth billboard and complete natural route evidence");
    check(exact.ledger.snapshot().source.sourceRasterMode==1&&exact.ledger.snapshot().targetBillboards==1&&
        exact.ledger.snapshot().targetDepthBillboards==1,
        "source raster1 does not imply a planar consumer");
    for(unsigned mutation=0;mutation<8;++mutation)for(bool final:{false,true}) {
        Fixture value(false,false,false,false,false,true,false,true);auto changed=value.source;
        switch(mutation) {
        case 0:changed.sourceRasterMode=3;break;case 1:changed.sourceRasterMode=0;break;
        case 2:changed.explicitOtherPerFacePrimDepth=false;break;case 3:changed.preserveDepth=false;break;
        case 4:changed.identity.generation++;break;case 5:changed.sourceFrame++;break;
        case 6:changed.avatarCookie++;break;default:changed.explicitOtherPerFacePrimMaskDepth=true;break;
        }
        if(final){value.observe();check(!value.ledger.finishFinal(value.frame,changed,true,true,true),"mode1 final binds unchanged actual source raster and ownership");}
        else check(!value.ledger.sealMain(value.frame,changed,1,1,true,true,true),"mode1 main binds unchanged actual source raster and ownership");
        result(value.ledger,Result::Fail,"distinct valid mode3 and every invalid metadata alias cannot replace actual mode1 source");
    }
    for(unsigned missing=0;missing<3;++missing) {
        Fixture value(false,false,false,false,false,true,false,true);value.cull();value.main();
        if(missing!=0)value.simple();if(missing!=1)value.body();if(missing!=2)value.alpha();
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"mode1 cannot infer missing native collector proofs from zero leaks");
        result(value.ledger,Result::Unavailable,"all original collector proofs remain mandatory for source raster1");
    }
    for(unsigned missing=0;missing<3;++missing) {
        Fixture value(false,false,false,false,false,true,false,true);
        check(!value.ledger.sealMain(value.frame,value.source,1,missing==2?0:1,missing!=0,missing!=1,true),
            "mode1 requires real retired source, real retired consumers and one depth billboard");
        result(value.ledger,Result::Unavailable,"actual source raster1 never substitutes for depth retirement evidence");
    }
    Fixture leak(false,false,false,false,false,true,false,true);leak.collector(Collector::Simple,true);
    check(!leak.ledger.noteSimpleCandidate(leak.frame,true),"mode1 source permission never allows target prim geometry leakage");
    result(leak.ledger,Result::Fail,"native target candidate remains a hard failure");
}
void otherPrimMaskDepthExclusion()
{
    Fixture exact(false,false,false,false,false,false,true);exact.observe();
    exact.collector(Collector::AlphaMask,true);
    check(exact.ledger.noteMaskCandidate(exact.frame,false),"unrelated MASK candidate remains allowed");
    exact.collector(Collector::AlphaMask,false);exact.finish();
    result(exact.ledger,Result::Pass,"MASK prim requires complete actual avatar/SIMPLE/MASK exclusion, main and final");
    for(unsigned mutation=0;mutation<11;++mutation)for(bool final:{false,true}) {
        Fixture value(false,false,false,false,false,false,true);auto changed=value.source;
        switch(mutation) {
        case 0:changed.explicitOtherPerFacePrimMaskDepth=false;break;case 1:changed.explicitOtherPerFacePrimDepth=true;break;
        case 2:changed.sourceRasterMode=1;break;case 3:changed.attachmentAlphaMask=false;break;
        case 4:changed.alphaMaskAttachmentDrawMask=1;break;case 5:changed.alphaMaskAttachmentDraws=1;break;
        case 6:changed.alphaMaskAttachmentCutoffs[0]=.5f;break;case 7:changed.alphaMaskAttachmentCutoffs[1]=.5f;break;
        case 8:changed.identity.generation++;break;case 9:changed.sourceFrame++;break;default:changed.avatarCookie++;break;
        }
        if(final){value.observe();value.collector(Collector::AlphaMask,true);value.collector(Collector::AlphaMask,false);
            check(!value.ledger.finishFinal(value.frame,changed,true,true,true),"MASK prim final cannot exchange full retired source/cutoff key");}
        else check(!value.ledger.sealMain(value.frame,changed,1,1,true,true,true),"MASK prim main cannot exchange source/cutoff key");
        result(value.ledger,Result::Fail,"source family, chronology and identity mismatches remain hard failures");
    }
    Fixture noMask(false,false,false,false,false,false,true);noMask.observe();
    check(!noMask.ledger.finishFinal(noMask.frame,noMask.source,true,true,true),"MASK collector cannot be inferred from zero leaks");
    result(noMask.ledger,Result::Unavailable,"MASK prim needs a paired successful MASK collector");
    for(bool masked:{false,true}) {
        Fixture leak(false,false,false,false,false,false,true);
        leak.collector(masked?Collector::AlphaMask:Collector::Simple,true);
        check(!(masked?leak.ledger.noteMaskCandidate(leak.frame,true):leak.ledger.noteSimpleCandidate(leak.frame,true)),
            "both target MASK and target SIMPLE candidates remain forbidden");
        result(leak.ledger,Result::Fail,"MASK admission never excuses target native geometry leakage");
    }
    for(unsigned omitted=0;omitted<4;++omitted) {
        Fixture value(false,false,false,false,false,false,true);value.cull();value.main();
        if(omitted!=0)value.simple();if(omitted!=1)value.body();if(omitted!=2)value.alpha();
        if(omitted!=3){value.collector(Collector::AlphaMask,true);value.collector(Collector::AlphaMask,false);}
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"every ordinary and MASK phase is independently mandatory");
        result(value.ledger,Result::Unavailable,"missing collector remains unavailable even with one correct depth billboard");
    }
}
void otherPrimMaskMode1DepthExclusion()
{
    Fixture exact(false,false,false,false,false,false,true,true);exact.observe();
    exact.collector(Collector::AlphaMask,true);exact.collector(Collector::AlphaMask,false);exact.finish();
    result(exact.ledger,Result::Pass,"actual MASK mode1 retains complete native SIMPLE/MASK/avatar exclusion and retired depth consumer");
    check(exact.ledger.snapshot().source.sourceRasterMode==1&&exact.ledger.snapshot().targetBillboards==1&&
        exact.ledger.snapshot().targetDepthBillboards==1,
        "mirrored MASK mode1 remains an exact depth source, never a planar inference");
    for(unsigned mutation=0;mutation<11;++mutation)for(bool final:{false,true}) {
        Fixture value(false,false,false,false,false,false,true,true);auto changed=value.source;
        switch(mutation) {
        case 0:changed.sourceRasterMode=3;break;case 1:changed.sourceRasterMode=0;break;
        case 2:changed.explicitOtherPerFacePrimMaskDepth=false;break;case 3:changed.preserveDepth=false;break;
        case 4:changed.identity.generation++;break;case 5:changed.sourceFrame++;break;
        case 6:changed.avatarCookie++;break;case 7:changed.explicitOtherPerFacePrimDepth=true;break;
        case 8:changed.alphaMaskAttachmentCutoffs[0]=.5f;break;
        case 9:changed.alphaMaskAttachmentCutoffs[1]=.5f;break;
        default:std::swap(changed.alphaMaskAttachmentCutoffs[0],changed.alphaMaskAttachmentCutoffs[1]);break;
        }
        if(final){value.observe();value.collector(Collector::AlphaMask,true);value.collector(Collector::AlphaMask,false);
            check(!value.ledger.finishFinal(value.frame,changed,true,true,true),"MASK mode1 final binds unchanged actual selector, cutoff chronology and lifetime");}
        else check(!value.ledger.sealMain(value.frame,changed,1,1,true,true,true),"MASK mode1 main binds unchanged actual source and cutoff key");
        result(value.ledger,Result::Fail,"valid mode3 or altered cutoff keys cannot substitute for actual MASK mode1 source");
    }
    for(unsigned missing=0;missing<4;++missing) {
        Fixture value(false,false,false,false,false,false,true,true);value.cull();value.main();
        if(missing!=0)value.simple();if(missing!=1)value.body();if(missing!=2)value.alpha();
        if(missing!=3){value.collector(Collector::AlphaMask,true);value.collector(Collector::AlphaMask,false);}
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"MASK mode1 cannot infer any missing collector from zero target leakage");
        result(value.ledger,Result::Unavailable,"all original collector proofs remain mandatory for masked source raster1");
    }
    for(unsigned missing=0;missing<3;++missing) {
        Fixture value(false,false,false,false,false,false,true,true);
        check(!value.ledger.sealMain(value.frame,value.source,1,missing==2?0:1,missing!=0,missing!=1,true),
            "MASK mode1 needs actual retired source/consumer and one depth billboard");
        result(value.ledger,Result::Unavailable,"masked source raster1 never replaces depth retirement proof");
    }
    for(bool mask:{false,true}) {
        Fixture leak(false,false,false,false,false,false,true,true);leak.collector(mask?Collector::AlphaMask:Collector::Simple,true);
        check(!(mask?leak.ledger.noteMaskCandidate(leak.frame,true):leak.ledger.noteSimpleCandidate(leak.frame,true)),
            "MASK mode1 source permission never excuses target MASK or SIMPLE geometry leakage");
        result(leak.ledger,Result::Fail,"native target candidates remain hard failures for both physical families");
    }
}
void otherPrimPlanarMode1Exclusion()
{
    Fixture exact(false,false,false,false,false,false,false,false,true);exact.observe();exact.finish();
    result(exact.ledger,Result::Pass,"separate SIMPLE planar mode1 retains complete source/consumer retirement and natural exclusion");
    check(exact.ledger.snapshot().source.explicitOtherPerFacePrimPlanar&&!exact.ledger.snapshot().source.preserveDepth&&
        exact.ledger.snapshot().targetBillboards==1&&!exact.ledger.snapshot().targetDepthBillboards,
        "explicit planar intent binds one billboard and zero depth billboards");
    for(unsigned mutation=0;mutation<8;++mutation)for(bool final:{false,true}) {
        Fixture value(false,false,false,false,false,false,false,false,true);auto changed=value.source;
        switch(mutation) {
        case 0:changed.sourceRasterMode=3;break;case 1:changed.sourceRasterMode=0;break;
        case 2:changed.explicitOtherPerFacePrimPlanar=false;break;case 3:changed.preserveDepth=true;break;
        case 4:changed.identity.generation++;break;case 5:changed.sourceFrame++;break;
        case 6:changed.avatarCookie++;break;default:changed.explicitOtherPerFacePrimDepth=true;break;
        }
        if(final){value.observe();check(!value.ledger.finishFinal(value.frame,changed,true,true,true),"planar final binds exact source and requested mode");}
        else check(!value.ledger.sealMain(value.frame,changed,1,0,true,true,true),"planar main binds exact source and requested mode");
        result(value.ledger,Result::Fail,"planar key and source incarnation cannot alias a depth or stale request");
    }
    Fixture wrongDepth(false,false,false,false,false,false,false,false,true);
    check(!wrongDepth.ledger.sealMain(wrongDepth.frame,wrongDepth.source,1,1,true,true,true),"source camera metadata never authorizes a depth billboard on planar request");
    result(wrongDepth.ledger,Result::Fail,"actual depth draw contradicts explicit planar profile");
    for(unsigned missing=0;missing<3;++missing) {
        Fixture value(false,false,false,false,false,false,false,false,true);
        check(!value.ledger.sealMain(value.frame,value.source,missing==2?0:1,0,missing!=0,missing!=1,true),
            "planar source needs actual source/consumer retirement and a positive billboard");
        result(value.ledger,Result::Unavailable,"zero depth billboards do not prove the planar consumer exists");
    }
    for(unsigned missing=0;missing<3;++missing) {
        Fixture value(false,false,false,false,false,false,false,false,true);value.cull();value.main();
        if(missing!=0)value.simple();if(missing!=1)value.body();if(missing!=2)value.alpha();
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"planar cannot infer a missing collector from zero leakage");
        result(value.ledger,Result::Unavailable,"all original natural routes and collectors remain mandatory");
    }
    Fixture leak(false,false,false,false,false,false,false,false,true);leak.collector(Collector::Simple,true);
    check(!leak.ledger.noteSimpleCandidate(leak.frame,true),"planar permission never excuses target SIMPLE geometry leakage");
    result(leak.ledger,Result::Fail,"target candidate remains a hard failure on planar route");
}
void otherPrimMaskPlanarMode1Exclusion()
{
    Fixture exact(false,false,false,false,false,false,false,false,false,1,true);exact.observe();exact.collector(Collector::AlphaMask,true);exact.collector(Collector::AlphaMask,false);exact.finish();
    result(exact.ledger,Result::Pass,"separate MASK planar mode1 retains complete source/consumer retirement and natural exclusion");
    check(exact.ledger.snapshot().source.explicitOtherPerFacePrimMaskPlanar&&!exact.ledger.snapshot().source.preserveDepth&&
        exact.ledger.snapshot().targetBillboards==1&&!exact.ledger.snapshot().targetDepthBillboards,
        "explicit planar intent binds one billboard and zero depth billboards");
    for(unsigned mutation=0;mutation<12;++mutation)for(bool final:{false,true}) {
        Fixture value(false,false,false,false,false,false,false,false,false,1,true);auto changed=value.source;
        switch(mutation) {
        case 0:changed.sourceRasterMode=3;break;case 1:changed.sourceRasterMode=0;break;
        case 2:changed.explicitOtherPerFacePrimMaskPlanar=false;break;case 3:changed.preserveDepth=true;break;
        case 4:changed.identity.generation++;break;case 5:changed.sourceFrame++;break;
        case 6:changed.avatarCookie++;break;case 7:changed.explicitOtherPerFacePrimDepth=true;break;
        case 8:std::swap(changed.alphaMaskAttachmentCutoffs[0],changed.alphaMaskAttachmentCutoffs[1]);break;
        case 9:changed.explicitOtherPerFacePrimMaskDepth=true;break;case 10:changed.explicitOtherPerFacePrimPlanar=true;break;
        default:changed.alphaMaskAttachmentCutoffs[7]=-0.f;break;
        }
        if(final){value.observe();value.collector(Collector::AlphaMask,true);value.collector(Collector::AlphaMask,false);check(!value.ledger.finishFinal(value.frame,changed,true,true,true),"planar final binds exact source and requested mode");}
        else check(!value.ledger.sealMain(value.frame,changed,1,0,true,true,true),"planar main binds exact source and requested mode");
        result(value.ledger,Result::Fail,"planar key and source incarnation cannot alias a depth or stale request");
    }
    Fixture wrongDepth(false,false,false,false,false,false,false,false,false,1,true);
    check(!wrongDepth.ledger.sealMain(wrongDepth.frame,wrongDepth.source,1,1,true,true,true),"source camera metadata never authorizes a depth billboard on planar request");
    result(wrongDepth.ledger,Result::Fail,"actual depth draw contradicts explicit planar profile");
    for(unsigned missing=0;missing<3;++missing) {
        Fixture value(false,false,false,false,false,false,false,false,false,1,true);
        check(!value.ledger.sealMain(value.frame,value.source,missing==2?0:1,0,missing!=0,missing!=1,true),
            "planar source needs actual source/consumer retirement and a positive billboard");
        result(value.ledger,Result::Unavailable,"zero depth billboards do not prove the planar consumer exists");
    }
    for(unsigned missing=0;missing<3;++missing) {
        Fixture value(false,false,false,false,false,false,false,false,false,1,true);value.cull();value.main();
        value.collector(Collector::AlphaMask,true);value.collector(Collector::AlphaMask,false);
        if(missing!=0)value.simple();if(missing!=1)value.body();if(missing!=2)value.alpha();
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"planar cannot infer a missing collector from zero leakage");
        result(value.ledger,Result::Unavailable,"all original natural routes and collectors remain mandatory");
    }
    Fixture missingMask(false,false,false,false,false,false,false,false,false,1,true);missingMask.observe();
    check(!missingMask.ledger.finishFinal(missingMask.frame,missingMask.source,true,true,true),"MASK planar requires its independent MASK collector pair");
    result(missingMask.ledger,Result::Unavailable,"no MASK collector cannot prove absence of leaked MASK geometry");
    Fixture maskLeak(false,false,false,false,false,false,false,false,false,1,true);maskLeak.collector(Collector::AlphaMask,true);
    check(!maskLeak.ledger.noteMaskCandidate(maskLeak.frame,true),"MASK planar role never excuses target MASK geometry leakage");
    result(maskLeak.ledger,Result::Fail,"target MASK candidate remains a hard failure on the fourth planar route");
    Fixture leak(false,false,false,false,false,false,false,false,false,1,true);leak.collector(Collector::Simple,true);
    check(!leak.ledger.noteSimpleCandidate(leak.frame,true),"planar permission never excuses target SIMPLE geometry leakage");
    result(leak.ledger,Result::Fail,"target candidate remains a hard failure on planar route");
}
void otherPrimMaskPlanarMode3Exclusion()
{
    Fixture exact(false,false,false,false,false,false,false,false,false,1,true,3);exact.observe();exact.collector(Collector::AlphaMask,true);exact.collector(Collector::AlphaMask,false);exact.finish();
    result(exact.ledger,Result::Pass,"separate MASK planar mode3 retains complete source/consumer retirement and natural exclusion");
    check(exact.ledger.snapshot().source.explicitOtherPerFacePrimMaskPlanar&&!exact.ledger.snapshot().source.preserveDepth&&
        exact.ledger.snapshot().targetBillboards==1&&!exact.ledger.snapshot().targetDepthBillboards,
        "explicit planar intent binds one billboard and zero depth billboards");
    for(unsigned mutation=0;mutation<12;++mutation)for(bool final:{false,true}) {
        Fixture value(false,false,false,false,false,false,false,false,false,1,true,3);auto changed=value.source;
        switch(mutation) {
        case 0:changed.sourceRasterMode=1;break;case 1:changed.sourceRasterMode=0;break;
        case 2:changed.explicitOtherPerFacePrimMaskPlanar=false;break;case 3:changed.preserveDepth=true;break;
        case 4:changed.identity.generation++;break;case 5:changed.sourceFrame++;break;
        case 6:changed.avatarCookie++;break;case 7:changed.explicitOtherPerFacePrimDepth=true;break;
        case 8:std::swap(changed.alphaMaskAttachmentCutoffs[0],changed.alphaMaskAttachmentCutoffs[1]);break;
        case 9:changed.explicitOtherPerFacePrimMaskDepth=true;break;case 10:changed.explicitOtherPerFacePrimPlanar=true;break;
        default:changed.alphaMaskAttachmentCutoffs[7]=-0.f;break;
        }
        if(final){value.observe();value.collector(Collector::AlphaMask,true);value.collector(Collector::AlphaMask,false);check(!value.ledger.finishFinal(value.frame,changed,true,true,true),"planar final binds exact source and requested mode");}
        else check(!value.ledger.sealMain(value.frame,changed,1,0,true,true,true),"planar main binds exact source and requested mode");
        result(value.ledger,Result::Fail,"planar key and source incarnation cannot alias a depth or stale request");
    }
    Fixture wrongDepth(false,false,false,false,false,false,false,false,false,1,true,3);
    check(!wrongDepth.ledger.sealMain(wrongDepth.frame,wrongDepth.source,1,1,true,true,true),"source camera metadata never authorizes a depth billboard on planar request");
    result(wrongDepth.ledger,Result::Fail,"actual depth draw contradicts explicit planar profile");
    for(unsigned missing=0;missing<3;++missing) {
        Fixture value(false,false,false,false,false,false,false,false,false,1,true,3);
        check(!value.ledger.sealMain(value.frame,value.source,missing==2?0:1,0,missing!=0,missing!=1,true),
            "planar source needs actual source/consumer retirement and a positive billboard");
        result(value.ledger,Result::Unavailable,"zero depth billboards do not prove the planar consumer exists");
    }
    for(unsigned missing=0;missing<3;++missing) {
        Fixture value(false,false,false,false,false,false,false,false,false,1,true,3);value.cull();value.main();
        value.collector(Collector::AlphaMask,true);value.collector(Collector::AlphaMask,false);
        if(missing!=0)value.simple();if(missing!=1)value.body();if(missing!=2)value.alpha();
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"planar cannot infer a missing collector from zero leakage");
        result(value.ledger,Result::Unavailable,"all original natural routes and collectors remain mandatory");
    }
    Fixture missingMask(false,false,false,false,false,false,false,false,false,1,true,3);missingMask.observe();
    check(!missingMask.ledger.finishFinal(missingMask.frame,missingMask.source,true,true,true),"MASK planar requires its independent MASK collector pair");
    result(missingMask.ledger,Result::Unavailable,"no MASK collector cannot prove absence of leaked MASK geometry");
    Fixture maskLeak(false,false,false,false,false,false,false,false,false,1,true,3);maskLeak.collector(Collector::AlphaMask,true);
    check(!maskLeak.ledger.noteMaskCandidate(maskLeak.frame,true),"MASK planar role never excuses target MASK geometry leakage");
    result(maskLeak.ledger,Result::Fail,"target MASK candidate remains a hard failure on the fourth planar route");
    Fixture leak(false,false,false,false,false,false,false,false,false,1,true,3);leak.collector(Collector::Simple,true);
    check(!leak.ledger.noteSimpleCandidate(leak.frame,true),"planar permission never excuses target SIMPLE geometry leakage");
    result(leak.ledger,Result::Fail,"target candidate remains a hard failure on planar route");
}
void otherPrimPlanarMode3Exclusion()
{
    Fixture exact(false,false,false,false,false,false,false,false,true,3);exact.observe();exact.finish();
    result(exact.ledger,Result::Pass,"separate SIMPLE planar mode3 retains complete source/consumer retirement and natural exclusion");
    check(exact.ledger.snapshot().source.explicitOtherPerFacePrimPlanar&&!exact.ledger.snapshot().source.preserveDepth&&
        exact.ledger.snapshot().targetBillboards==1&&!exact.ledger.snapshot().targetDepthBillboards,
        "explicit planar intent binds one billboard and zero depth billboards");
    for(unsigned mutation=0;mutation<8;++mutation)for(bool final:{false,true}) {
        Fixture value(false,false,false,false,false,false,false,false,true,3);auto changed=value.source;
        switch(mutation) {
        case 0:changed.sourceRasterMode=1;break;case 1:changed.sourceRasterMode=0;break;
        case 2:changed.explicitOtherPerFacePrimPlanar=false;break;case 3:changed.preserveDepth=true;break;
        case 4:changed.identity.generation++;break;case 5:changed.sourceFrame++;break;
        case 6:changed.avatarCookie++;break;default:changed.explicitOtherPerFacePrimDepth=true;break;
        }
        if(final){value.observe();check(!value.ledger.finishFinal(value.frame,changed,true,true,true),"planar final binds exact source and requested mode");}
        else check(!value.ledger.sealMain(value.frame,changed,1,0,true,true,true),"planar main binds exact source and requested mode");
        result(value.ledger,Result::Fail,"planar key and source incarnation cannot alias a depth or stale request");
    }
    Fixture wrongDepth(false,false,false,false,false,false,false,false,true,3);
    check(!wrongDepth.ledger.sealMain(wrongDepth.frame,wrongDepth.source,1,1,true,true,true),"source camera metadata never authorizes a depth billboard on planar request");
    result(wrongDepth.ledger,Result::Fail,"actual depth draw contradicts explicit planar profile");
    for(unsigned missing=0;missing<3;++missing) {
        Fixture value(false,false,false,false,false,false,false,false,true,3);
        check(!value.ledger.sealMain(value.frame,value.source,missing==2?0:1,0,missing!=0,missing!=1,true),
            "planar source needs actual source/consumer retirement and a positive billboard");
        result(value.ledger,Result::Unavailable,"zero depth billboards do not prove the planar consumer exists");
    }
    for(unsigned missing=0;missing<3;++missing) {
        Fixture value(false,false,false,false,false,false,false,false,true,3);value.cull();value.main();
        if(missing!=0)value.simple();if(missing!=1)value.body();if(missing!=2)value.alpha();
        check(!value.ledger.finishFinal(value.frame,value.source,true,true,true),"planar cannot infer a missing collector from zero leakage");
        result(value.ledger,Result::Unavailable,"all original natural routes and collectors remain mandatory");
    }
    Fixture leak(false,false,false,false,false,false,false,false,true,3);leak.collector(Collector::Simple,true);
    check(!leak.ledger.noteSimpleCandidate(leak.frame,true),"planar permission never excuses target SIMPLE geometry leakage");
    result(leak.ledger,Result::Fail,"target candidate remains a hard failure on planar route");
}
void planarIndexedAttachmentExclusion()
{
    for(bool mask:{false,true}) {
        Fixture exact(mask,false,true,false,true);exact.observe();
        if(mask){exact.collector(Collector::AlphaMask,true);exact.collector(Collector::AlphaMask,false);}
        exact.finish();result(exact.ledger,Result::Pass,"explicit planar indexed source retains complete natural exclusion evidence");
        check(exact.ledger.snapshot().targetBillboards==1&&exact.ledger.snapshot().targetDepthBillboards==0&&
            exact.ledger.snapshot().source.nativeAttachmentRuns==3,
            "one physical planar billboard remains distinct from three native texture runs and zero depth billboards");
        Fixture wrongDepth(mask,false,true,false,true);
        check(!wrongDepth.ledger.sealMain(wrongDepth.frame,wrongDepth.source,1,1,true,true,true),"planar indexed consumer cannot silently acquire a depth billboard");
        result(wrongDepth.ledger,Result::Fail,"contradictory actual planar consumer depth count fails");
        Fixture absent(mask,false,true,false,true);
        check(!absent.ledger.sealMain(absent.frame,absent.source,0,0,true,true,true),"zero depth billboards cannot stand in for missing planar billboard");
        result(absent.ledger,Result::Unavailable,"one physical planar consumer remains positively mandatory");
        for(unsigned omitted=0;omitted<(mask?4u:3u);++omitted) {
            Fixture missing(mask,false,true,false,true);missing.cull();missing.main();
            if(omitted!=0)missing.simple();if(omitted!=1)missing.body();if(omitted!=2)missing.alpha();
            if(mask&&omitted!=3){missing.collector(Collector::AlphaMask,true);missing.collector(Collector::AlphaMask,false);}
            check(!missing.ledger.finishFinal(missing.frame,missing.source,true,true,true),"planar indexed mode cannot infer a missing collector from zero candidate counts");
            result(missing.ledger,Result::Unavailable,"all original avatar and SIMPLE/MASK collector proofs remain mandatory in planar indexed mode");
        }
        for(bool planar:{false,true}) for(bool final:{false,true}) for(unsigned field=0;field<5;++field) {
            Fixture value(mask,false,planar,false,true);auto changed=value.source;
            if(field==0){changed.preserveDepth=planar;changed.planarWorldIndexed=!planar;}
            if(field==1)changed.preserveDepth=!changed.preserveDepth;
            if(field==2)changed.planarWorldIndexed=!changed.planarWorldIndexed;
            if(field==3)changed.planarWorldMask=true;
            if(field==4) {
                changed.indexedAttachment=false;changed.nativeAttachmentRuns=0;
                changed.nativeAlphaMaskRunMask=0;changed.nativeAlphaMaskRunCutoffs.fill(0.f);
            }
            if(final) {
                value.observe();if(mask){value.collector(Collector::AlphaMask,true);value.collector(Collector::AlphaMask,false);}
                check(!value.ledger.finishFinal(value.frame,changed,true,true,true),"final cannot exchange valid planar/depth source leases or migrate mode/profile flags");
            } else check(!value.ledger.sealMain(value.frame,changed,1,planar?0:1,true,true,true),"main cannot exchange valid planar/depth source leases or migrate mode/profile flags");
            result(value.ledger,Result::Fail,"both indexed consumer modes bind immutable explicit source mode through main and final");
        }
        for(unsigned missing=0;missing<2;++missing) {
            Fixture lease(mask,false,true,false,true);
            check(!lease.ledger.sealMain(lease.frame,lease.source,1,0,missing!=0,missing!=1,true),"planar indexed source and consumer leases must both actually retire");
            result(lease.ledger,Result::Unavailable,"planar mode cannot infer source or consumer retirement from a unique billboard");
        }
        Fixture leak(mask,false,true,false,true);leak.collector(Collector::Simple,true);
        check(!leak.ledger.noteSimpleCandidate(leak.frame,true),"planar indexed target or overlapping SIMPLE geometry remains forbidden");
        result(leak.ledger,Result::Fail,"planar profile never weakens physical SIMPLE candidate exclusion");
    }
    Fixture leak(true,false,true,false,true);leak.collector(Collector::AlphaMask,true);
    check(!leak.ledger.noteMaskCandidate(leak.frame,true),"planar indexed target MASK candidate is still an independent leak");
    result(leak.ledger,Result::Fail,"planar profile never weakens physical MASK candidate exclusion");
}
}
int main()
{
    try {
        positives(); foreignGeometry(); leaks(); missingEvidence(); identities(); retirementAndFinal(); duplicateAndSequence(); maskExclusion(); twoMaskRootExclusion(); planarMaskExclusion(); mixedWorldExclusion(); indexedAttachmentExclusion(); planarIndexedAttachmentExclusion(); otherPrimDepthExclusion(); otherTwoPrimMode3DepthExclusion(); otherPrimMode1DepthExclusion(); otherPrimMaskDepthExclusion(); otherPrimMaskMode1DepthExclusion(); otherPrimPlanarMode1Exclusion(); otherPrimPlanarMode3Exclusion(); otherPrimMaskPlanarMode1Exclusion(); otherPrimMaskPlanarMode3Exclusion();
        std::cout<<"PASS: "<<checks<<" world impostor exclusion CPU controls\n";
        return 0;
    }
    catch(const std::exception& failure) {
        std::cerr<<"FAIL after "<<checks<<" checks: "<<failure.what()<<"\n";
        return 1;
    }
}
