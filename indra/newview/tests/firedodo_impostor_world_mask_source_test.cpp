// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_impostor_world_mask_source.h"
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
using firedodo_native::ImpostorWorldMaskSourceTape;
unsigned checks=0;
void check(bool value,const char* reason)
{
    ++checks;if(!value)throw std::runtime_error(reason);
}
ImpostorWorldMaskSourceTape fixture(bool reversed=false)
{
    ImpostorWorldMaskSourceTape value;
    check(value.configure(2,{{3,2}}),"two exact root face slots configure");
    if(reversed) {
        check(value.record(1,3,.75f),"second root can be collected first");
        check(value.record(0,6,.25f),"batched first-root faces preserve ownership");
        check(value.record(0,1,.5f),"first-root last physical draw completes source");
    }
    else {
        check(value.record(0,1,.5f),"first root physical draw recorded");
        check(value.record(1,3,.75f),"second root interleaves physical draws");
        check(value.record(0,6,.25f),"first root remaining faces complete source");
    }
    return value;
}
void positives()
{
    ImpostorWorldMaskSourceTape empty;
    check(!empty.complete()&&!empty.sameFaceOwnership(empty),"default source cannot prove empty ownership");
    auto value=fixture();auto reversed=fixture(true);
    check(value.complete()&&reversed.complete(),"all roots and every face are positively owned");
    check(value.drawCount()==3&&value.rootDraws()==std::array<std::size_t,2>{{2,1}},"physical and per-root draw census retained");
    check(value.drawCutoffs()==std::array<float,8>{{.5f,.75f,.25f,0,0,0,0,0}},"actual physical cutoff order retained with zero unused slots");
    check(value.matchesDrawCutoffs(value.drawCutoffs(),3),"exact source packet cutoff bits bind");
    check(!value.matchesDrawCutoffs(reversed.drawCutoffs(),3),"physical packet cutoff order is not inferred from current face ownership");
    check(value.sameFaceOwnership(reversed)&&reversed.sameFaceOwnership(value),"current face proof permits physical interleaving without swapping roots");
    ImpostorWorldMaskSourceTape one;
    check(one.configure(1,{{2,0}})&&one.record(0,3,0.f)&&one.complete(),"one-root v2 zero cutoff remains explicit mask admission");
    ImpostorWorldMaskSourceTape maximum;
    check(maximum.configure(2,{{8,8}}),"two roots retain original per-root face bounds");
    for(unsigned draw=0;draw<8;++draw)
        check(maximum.record(draw%2,3u<<((draw/2)*2),draw==7?1.f:.5f),"eight physical draws cover sixteen positively owned faces");
    check(maximum.complete()&&maximum.drawCount()==8&&maximum.rootDraws()==std::array<std::size_t,2>{{4,4}},"shared total physical draw bound is eight");
}
void invalidTuples()
{
    for(unsigned which=0;which<6;++which) {
        ImpostorWorldMaskSourceTape value;
        const std::size_t roots=which==0?0:which==1?3:which==2?1:2;
        const std::array<std::size_t,2> faces=which==2?std::array<std::size_t,2>{{2,1}}:
            which==3?std::array<std::size_t,2>{{0,1}}:which==4?std::array<std::size_t,2>{{1,0}}:
            which==5?std::array<std::size_t,2>{{1,9}}:std::array<std::size_t,2>{{1,1}};
        check(!value.configure(roots,faces)&&!value.complete(),"invalid roots/faces tuple fails closed");
        check(!value.configure(1,{{1,0}})&&!value.record(0,1,.5f),"failed configuration cannot be reset into a later pass");
    }
    ImpostorWorldMaskSourceTape unconfigured;
    check(!unconfigured.record(0,1,.5f)&&!unconfigured.complete(),"record before configure cannot invent source ownership");
    check(!unconfigured.configure(1,{{1,0}})&&!unconfigured.record(0,1,.5f),"unconfigured failure cannot be reset into later owned proof");
    for(unsigned which=0;which<9;++which) {
        ImpostorWorldMaskSourceTape value;check(value.configure(2,{{2,1}}),"negative configured tuple remains valid");
        const float cutoff=which==3?-.01f:which==4?1.01f:which==5?(std::numeric_limits<float>::quiet_NaN)():
            which==7?(std::numeric_limits<float>::infinity)():which==8?-(std::numeric_limits<float>::infinity)():.5f;
        check(!value.record(which==0?2:0,which==1?0:which==2?4:1,cutoff,which!=6),"foreign root/empty or unowned face/cutoff/family rejects independently");
        check(!value.complete()&&!value.record(0,3,.5f),"invalid record is monotonic and cannot be repaired");
    }
    auto duplicate=fixture();
    check(!duplicate.record(0,1,.5f)&&!duplicate.complete(),"duplicate owned face invalidates completed source");
    auto reconfigured=fixture();
    check(!reconfigured.configure(2,{{3,2}})&&!reconfigured.complete(),"duplicate configure cannot erase earlier proof");
    ImpostorWorldMaskSourceTape missing;
    check(missing.configure(2,{{2,2}})&&missing.record(0,3,.5f)&&!missing.complete(),"one complete root cannot stand in for unobserved other root");
    check(missing.record(1,1,.5f)&&!missing.complete(),"one missing owned face remains incomplete");
    check(!missing.sameFaceOwnership(missing)&&!missing.matchesDrawCutoffs(missing.drawCutoffs(),2),"incomplete source supplies no identity proof");
    ImpostorWorldMaskSourceTape overflow;
    check(overflow.configure(2,{{8,8}}),"draw-budget negative case configures full face budget");
    for(unsigned face=0;face<8;++face)check(overflow.record(0,1u<<face,.5f),"first root uses exact total draw budget");
    check(!overflow.complete()&&!overflow.record(1,1,.5f)&&!overflow.complete(),"ninth physical draw cannot expand budget to complete second root");
}
void exactIdentity()
{
    const auto original=fixture();
    for(unsigned slot=0;slot<8;++slot) {
        auto cutoffs=original.drawCutoffs();cutoffs[slot]=slot<3?0.f:.5f;
        check(!original.matchesDrawCutoffs(cutoffs,3),"every source cutoff slot is bitwise bound including unused slots");
    }
    check(!original.matchesDrawCutoffs(original.drawCutoffs(),2)&&!original.matchesDrawCutoffs(original.drawCutoffs(),4),"source packet draw count remains exact");
    for(unsigned which=0;which<3;++which) {
        ImpostorWorldMaskSourceTape changed;
        check(changed.configure(2,{{3,2}}),"ownership negative configured");
        check(changed.record(0,1,which==0?.125f:.5f),"first-root owned cutoff captured");
        check(changed.record(1,3,which==1?.125f:.75f),"second-root owned cutoff captured");
        check(changed.record(0,6,which==2?.125f:.25f)&&changed.complete(),"changed proof is individually complete");
        check(!original.sameFaceOwnership(changed),"any root/face cutoff change cannot reuse source");
    }
    ImpostorWorldMaskSourceTape positive,negative;
    check(positive.configure(2,{{1,1}})&&negative.configure(2,{{1,1}}),"signed zero proofs configure");
    check(positive.record(0,1,0.f)&&positive.record(1,1,.5f)&&negative.record(0,1,-0.f)&&negative.record(1,1,.5f),"active signed zeros remain valid original cutoffs");
    check(positive.complete()&&negative.complete()&&!positive.sameFaceOwnership(negative),"face identity preserves cutoff zero sign");
    check(!positive.matchesDrawCutoffs(negative.drawCutoffs(),2),"physical packet identity preserves cutoff zero sign");
    auto unused=positive.drawCutoffs();unused[7]=-0.f;
    check(!positive.matchesDrawCutoffs(unused,2),"unused cutoff positive zero cannot silently change bits");
    ImpostorWorldMaskSourceTape different;
    check(different.configure(2,{{1,3}})&&different.record(0,1,.5f)&&different.record(1,7,.5f)&&different.complete(),"different root-face census independently complete");
    check(!positive.sameFaceOwnership(different),"same aggregate face or draw totals cannot substitute different root slots");
    ImpostorWorldMaskSourceTape left,right;
    check(left.configure(2,{{2,2}})&&right.configure(2,{{2,2}}),"per-root count negative uses identical face census");
    check(left.record(0,3,.5f)&&left.record(1,1,.5f)&&left.record(1,2,.5f)&&left.complete(),"left physical draws fully owned");
    check(right.record(0,1,.5f)&&right.record(0,2,.5f)&&right.record(1,3,.5f)&&right.complete(),"right physical draws fully owned");
    check(left.drawCount()==right.drawCount()&&!left.sameFaceOwnership(right),"identical total draws and every face cutoff do not hide changed per-root draw ownership");
}
ImpostorWorldMaskSourceTape mixedFixture(bool maskRootFirst=false,bool reverseMaskDraws=false)
{
    ImpostorWorldMaskSourceTape value;
    const std::array<std::size_t,2> faces{{3,2}};
    check(value.configureMixed(faces,{{maskRootFirst,!maskRootFirst}}),"mixed profile explicitly freezes one SIMPLE and one MASK root");
    const auto simple=maskRootFirst?1u:0u,mask=maskRootFirst?0u:1u;
    check(value.record(simple,1,0.f,false),"actual SIMPLE prefix first draw recorded");
    check(value.record(simple,((1u<<static_cast<unsigned>(faces[simple]))-1u)^1u,0.f,false),"all SIMPLE root faces precede MASK source family");
    const auto rest=((1u<<static_cast<unsigned>(faces[mask]))-1u)^1u;
    check(value.record(mask,reverseMaskDraws?rest:1u,reverseMaskDraws?.5f:.25f,true),"actual MASK suffix first draw recorded");
    check(value.record(mask,reverseMaskDraws?1u:rest,reverseMaskDraws?.25f:.5f,true),"actual MASK suffix completes each root exactly once");
    return value;
}
void mixedFamilies()
{
    for(bool maskRootFirst:{false,true}) {
        const auto source=mixedFixture(maskRootFirst),current=mixedFixture(maskRootFirst,true);
        check(source.complete()&&current.complete(),"canonical root ordering is independent from source family ordering");
        check(source.drawCount()==4&&source.maskDrawCount()==2&&source.drawAlphaMaskBits()==12,
            "actual physical MASK subset census is a strict suffix after SIMPLE prefix");
        check(source.rootDraws()==std::array<std::size_t,2>{{2,2}},"each mixed root has positive independently owned draws");
        check(source.drawCutoffs()==std::array<float,8>{{0,0,.25f,.5f,0,0,0,0}},"opaque and unused cutoff slots are positive zero");
        check(source.sameFaceOwnership(current)&&!source.matchesDrawCutoffs(current.drawCutoffs(),4),
            "current ownership may reorder within-family draws without claiming historical physical source order");
        check(source.matchesDrawCutoffs(source.drawCutoffs(),4),"physical source cutoff order remains independently exact");
        auto opaqueSign=source.drawCutoffs();opaqueSign[0]=-0.f;
        check(!source.matchesDrawCutoffs(opaqueSign,4),"physical opaque cutoff zero sign is bound exactly");
    }
    for(const auto families:{std::array<bool,2>{{false,false}},std::array<bool,2>{{true,true}}}) {
        ImpostorWorldMaskSourceTape invalid;
        check(!invalid.configureMixed({{1,1}},families)&&!invalid.complete(),"mixed admission requires both positive distinct root families");
        check(!invalid.configure(1,{{1,0}})&&!invalid.record(0,1,.5f),"invalid mixed configuration cannot be rehabilitated");
    }
    for(unsigned which=0;which<6;++which) {
        ImpostorWorldMaskSourceTape invalid;check(invalid.configureMixed({{1,1}},{{false,true}}),"negative mixed tuple configures");
        const auto root=which==0?1u:0u;
        const auto cutoff=which==2?.25f:which==3?-0.f:0.f;
        const bool family=which==1;
        if(which==4) {
            check(invalid.record(1,1,.5f,true),"MASK before SIMPLE remains observable until forbidden later family");
            check(!invalid.record(0,1,0.f,false),"SIMPLE after MASK violates actual physical source phase order");
        }
        else if(which==5)check(!invalid.record(2,1,.5f,true),"foreign mixed root is not owned by either family");
        else check(!invalid.record(root,1,cutoff,family),"root family or opaque cutoff bits cannot change");
        check(!invalid.complete()&&!invalid.record(0,1,0.f,false),"mixed record failure is monotonic");
    }
    ImpostorWorldMaskSourceTape maximum;check(maximum.configureMixed({{8,8}},{{false,true}}),"mixed roots retain per-root face bounds");
    for(unsigned draw=0;draw<8;++draw)
        check(maximum.record(draw<4?0:1,3u<<((draw%4)*2),draw<4?0.f:.5f,draw>=4),"eight owned physical draws retain SIMPLE then MASK order");
    check(maximum.complete()&&maximum.drawAlphaMaskBits()==240&&maximum.maskDrawCount()==4,"mixed shared draw budget remains eight");
    ImpostorWorldMaskSourceTape overflow;check(overflow.configureMixed({{8,1}},{{false,true}}),"mixed overflow control configures");
    for(unsigned face=0;face<8;++face)check(overflow.record(0,1u<<face,0.f,false),"SIMPLE can consume budget but cannot imply MASK completion");
    check(!overflow.complete()&&!overflow.record(1,1,.5f,true),"ninth MASK draw cannot expand shared source budget");
    const auto source=mixedFixture();
    auto changed=mixedFixture(true);
    check(!source.sameFaceOwnership(changed),"exchanging canonical root families cannot reuse source face ownership");
    ImpostorWorldMaskSourceTape positive,negative;
    check(positive.configureMixed({{1,1}},{{false,true}})&&negative.configureMixed({{1,1}},{{false,true}}),"mixed signed MASK-zero proofs configure");
    check(positive.record(0,1,0.f,false)&&negative.record(0,1,0.f,false)&&
        positive.record(1,1,0.f,true)&&negative.record(1,1,-0.f,true),"genuine MASK signed zero remains valid after canonical opaque zero");
    check(positive.complete()&&negative.complete()&&negative.drawAlphaMaskBits()==2&&negative.maskDrawCount()==1,
        "zero MASK cutoff never infers an opaque family");
    check(!positive.sameFaceOwnership(negative)&&!positive.matchesDrawCutoffs(negative.drawCutoffs(),2),
        "mixed MASK-zero sign is bound in both face and physical source identity");
}
}
int main()
{
    try {positives();invalidTuples();exactIdentity();mixedFamilies();std::cout<<"PASS: "<<checks<<" world mask source CPU controls\n";return 0;}
    catch(const std::exception& failure){std::cerr<<"FAIL after "<<checks<<" checks: "<<failure.what()<<'\n';return 1;}
}
