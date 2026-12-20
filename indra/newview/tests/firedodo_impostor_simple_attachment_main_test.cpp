// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_simple_attachment_main.h"
#include <iostream>
#include <stdexcept>

namespace impostor_simple_attachment_main_test {
using namespace firedodo_native;
using Ticket=ImpostorSimpleAttachmentMainTicket;
using Range=ImpostorSimpleAttachmentMainRange;
using Capture=ImpostorSimpleAttachmentMainCapture;
using Route=ImpostorSimpleAttachmentMainRoute;
static unsigned checks=0;
static void check(bool value,const char* message) { ++checks; if(!value) throw std::runtime_error(message); }
static Ticket ticket(std::size_t faces=2) { Ticket value; value.mainFrame=901; value.sourceFrame=801;
    value.identity={1701,1702,1,1703}; value.avatarCookie=91; value.attachmentCookies[0]=771;
    value.rootFaces[0]=faces; value.expectedFaces=faces; return value; }
static Range range(unsigned which=0) { Range value; value.drawCookie=101+which; value.bufferCookie=201; value.attachmentCookie=771;
    value.first=which*4; value.last=value.first+3; value.offset=which*6; value.count=6; value.faces=1; return value; }
static Range unrelated() { auto value=range(); value.drawCookie=301; value.bufferCookie=401; value.faces=0; value.attachmentCookie=0; return value; }
static Ticket pairedTicket() {
    auto value=ticket(6); value.attachmentCookies[1]=883; value.rootFaces[1]=6; value.expectedFaces=12; return value;
}
static std::array<Range,3> cubeRanges() {
    std::array<Range,3> result{};
    result[0]=range(); result[0].drawCookie=501; result[0].bufferCookie=601;
    result[0].first=0; result[0].last=23; result[0].offset=0; result[0].count=36; result[0].faces=6;
    result[1]=range(); result[1].attachmentCookie=883; result[1].drawCookie=502; result[1].bufferCookie=602;
    result[1].first=0; result[1].last=11; result[1].offset=0; result[1].count=18; result[1].faces=3;
    result[2]=result[1]; result[2].drawCookie=503; result[2].first=12; result[2].last=23; result[2].offset=18;
    return result;
}
static Ticket mixedTicket(bool maskRootFirst=false,bool depth=false) {
    auto value=pairedTicket();value.mixedFamilies=true;value.preserveDepth=depth;
    value.rootAlphaMask={{maskRootFirst,!maskRootFirst}};value.sourceDraws=3;value.sourceRootDraws={{1,2}};
    value.sourceAlphaMaskDrawMask=maskRootFirst?4u:6u;
    value.sourceAlphaMaskCutoffs=maskRootFirst?std::array<float,8>{{0,0,.5f,0,0,0,0,0}}:
        std::array<float,8>{{0,.25f,.5f,0,0,0,0,0}};
    return value;
}
static void observeMixedFamily(Capture& capture,const Ticket& selected,const std::array<Range,3>& owned,bool family) {
    for(const auto& draw:owned) {
        const auto root=draw.attachmentCookie==selected.attachmentCookies[0]?0u:1u;
        if(selected.rootAlphaMask[root]==family)
            check(capture.observe(selected,draw)==Route::Exclude,"actual GL family draw excludes its own immutable union interval once");
    }
}
static void mixedCpu() {
    using Progress=ImpostorSimpleAttachmentMainProgress;
    const auto owned=cubeRanges();
    for(bool maskRootFirst:{false,true}) for(bool depth:{false,true}) {
        const auto selected=mixedTicket(maskRootFirst,depth);
        check(selected.valid(),"explicit mixed ticket binds actual source families, subset cutoff slots and consumer mode");
        auto reordered=owned;std::swap(reordered[0],reordered[2]);
        Capture capture;auto borrowed=owned;
        check(capture.arm(selected,borrowed.data(),borrowed.size())&&capture.matchesRanges(selected,reordered.data(),reordered.size()),
            "one full union bank retains root ordering while current full proof may enumerate immutable ranges in another order");
        borrowed[0].count=99;
        check(capture.beginFamily(selected,false),"actual SIMPLE pool positively begins first family");
        auto simpleWorld=unrelated();
        check(capture.observe(selected,simpleWorld)==Route::Capture,"unrelated actual SIMPLE geometry remains captured");
        observeMixedFamily(capture,selected,owned,false);
        check(capture.finishFamily(selected,false)==Progress::Pending&&!capture.stats().complete,
            "first family completes locally without accepting or publishing the global union");
        const auto pending=capture.stats();auto forged=pending;forged.complete=true;
        check(!validImpostorSimpleAttachmentMainCompletion(selected,forged)&&pending.missing>0,
            "forged early complete flag cannot replace missing MASK family and union census");
        check(capture.matchesRanges(selected,owned.data(),owned.size())&&capture.beginFamily(selected,true),
            "second actual pool revalidates the same full union ticket and range bank");
        auto maskWorld=unrelated();maskWorld.drawCookie+=1;
        check(capture.observe(selected,maskWorld)==Route::Capture,"unrelated actual MASK geometry remains captured");
        observeMixedFamily(capture,selected,owned,true);
        check(capture.finishFamily(selected,true)==Progress::Complete&&capture.stats().complete&&
            validImpostorSimpleAttachmentMainCompletion(selected,capture.stats()),
            "both exactly once family closures certify the complete original root union");
        const auto stats=capture.stats();
        check(stats.expected==3&&stats.excluded==3&&stats.unrelated==2&&stats.examined==5&&
            stats.excludedRootDraws==selected.sourceRootDraws&&stats.excludedRootFaces==selected.rootFaces&&
            stats.familyBegins==std::array<std::size_t,2>{{1,1}}&&stats.familyEnds==stats.familyBegins&&
            stats.familyCompletions==stats.familyBegins&&stats.familyOpen==std::array<bool,2>{},
            "global and independent family proof counters remain inspectable without a subset ticket");
        for(unsigned field=0;field<9;++field) {
            auto invalid=stats;
            if(field==0)invalid.familyBegins[0]=0;
            if(field==1)invalid.familyEnds[1]=0;
            if(field==2)invalid.familyCompletions[0]=2;
            if(field==3)invalid.familyOpen[1]=true;
            if(field==4)++invalid.familyExpectedDraws[0];
            if(field==5)++invalid.familyExcludedDraws[1];
            if(field==6)--invalid.familyExpectedFaces[0];
            if(field==7)--invalid.familyExcludedFaces[1];
            if(field==8)std::swap(invalid.excludedRootDraws[0],invalid.excludedRootDraws[1]);
            check(!validImpostorSimpleAttachmentMainCompletion(selected,invalid),"final validation independently rejects forged family/root proof counters");
        }
        check(capture.finishFamily(selected,true)==Progress::Rejected&&!capture.stats().complete,
            "completed mixed union cannot be spent twice");
        auto otherMode=selected;otherMode.preserveDepth=!depth;
        Capture changedMode;check(otherMode.valid()&&!sameImpostorSimpleAttachmentMainTicket(selected,otherMode)&&
            changedMode.arm(selected,owned.data(),owned.size())&&!changedMode.beginFamily(otherMode,false),
            "both cross-mode ticket substitutions reject despite identical source image metadata");
    }
    const auto selected=mixedTicket();
    for(unsigned field=0;field<13;++field) {
        auto invalid=selected;
        if(field==0)invalid.mixedFamilies=false;
        if(field==1)invalid.alphaMask=true;
        if(field==2)invalid.rootAlphaMask={{true,true}};
        if(field==3)invalid.rootAlphaMask={{false,false}};
        if(field==4)invalid.sourceDraws=9;
        if(field==5)invalid.sourceRootDraws[0]=0;
        if(field==6)invalid.sourceRootDraws={{2,2}};
        if(field==7)invalid.sourceAlphaMaskDrawMask=3;
        if(field==8)invalid.sourceAlphaMaskDrawMask=7;
        if(field==9)invalid.sourceAlphaMaskCutoffs[0]=.5f;
        if(field==10)invalid.sourceAlphaMaskCutoffs[0]=-0.f;
        if(field==11)invalid.sourceAlphaMaskCutoffs[3]=.5f;
        if(field==12)invalid.sourceAlphaMaskCutoffs[1]=(std::numeric_limits<float>::quiet_NaN)();
        Capture rejected;check(!invalid.valid()&&!rejected.arm(invalid,owned.data(),owned.size()),
            "invalid mixed profile/source budget/root family/MASK suffix/cutoff cannot arm union capture");
    }
    for(unsigned field=0;field<5;++field) {
        auto changed=selected;
        if(field==0)std::swap(changed.rootAlphaMask[0],changed.rootAlphaMask[1]);
        if(field==0){changed.sourceAlphaMaskDrawMask=4;changed.sourceAlphaMaskCutoffs={{0,0,.5f,0,0,0,0,0}};}
        if(field==1)++changed.identity.generation;
        if(field==2)++changed.mainFrame;
        if(field==3)std::swap(changed.attachmentCookies[0],changed.attachmentCookies[1]);
        if(field==4)changed.sourceAlphaMaskCutoffs[1]=.125f;
        Capture rejected;check(changed.valid()&&!sameImpostorSimpleAttachmentMainTicket(selected,changed)&&
            rejected.arm(selected,owned.data(),owned.size())&&!rejected.beginFamily(changed,false),
            "individually valid changed source, canonical root or cutoff ticket cannot enter either family");
    }
    for(unsigned mode=0;mode<13;++mode) {
        Capture rejected;check(rejected.arm(selected,owned.data(),owned.size()),"mixed chronology negative freezes full union");
        if(mode==0)check(!rejected.beginFamily(selected,true),"MASK pool cannot precede actual SIMPLE closure");
        if(mode==1)check(rejected.observe(selected,owned[0])==Route::Reject,"physical observation requires an open actual family");
        if(mode==2)check(rejected.finishFamily(selected,false)==Progress::Rejected,"family end cannot invent begin");
        if(mode==3)check(!rejected.finish(selected),"legacy finish cannot bypass mixed two-pool transaction");
        if(mode>=4) {
            check(rejected.beginFamily(selected,false),"negative actual SIMPLE pool opens");
            if(mode==4)check(!rejected.beginFamily(selected,true),"two pool families cannot be open together");
            if(mode==5)check(rejected.finishFamily(selected,false)==Progress::Rejected,"missing SIMPLE physical subset cannot finish locally");
            if(mode==6)check(rejected.observe(selected,owned[1])==Route::Reject,"MASK-owned interval cannot be spent in SIMPLE pool");
            if(mode==7)check(rejected.observe(selected,owned[0],false)==Route::Reject,"unexecuted GL cannot authorize native exclusion");
            if(mode==8) {
                auto overlap=unrelated();overlap.bufferCookie=owned[1].bufferCookie;overlap.offset=owned[1].offset;
                check(rejected.observe(selected,overlap)==Route::Reject,"SIMPLE pool guards foreign overlap against future MASK-owned ranges too");
            }
            if(mode==9) {
                observeMixedFamily(rejected,selected,owned,false);
                check(rejected.finishFamily(selected,false)==Progress::Pending&&!rejected.finish(selected),
                    "pending first family cannot be promoted through legacy finish");
            }
            if(mode==10) {
                observeMixedFamily(rejected,selected,owned,false);
                check(rejected.finishFamily(selected,false)==Progress::Pending&&!rejected.beginFamily(selected,false),
                    "completed SIMPLE family cannot be opened a second time");
            }
            if(mode==11)check(rejected.observe(selected,owned[0])==Route::Exclude&&rejected.observe(selected,owned[0])==Route::Reject,
                "duplicate actual SIMPLE draw cannot supply another family or root");
            if(mode==12) {
                observeMixedFamily(rejected,selected,owned,false);
                check(rejected.finishFamily(selected,false)==Progress::Pending&&rejected.beginFamily(selected,true)&&
                    rejected.finishFamily(selected,true)==Progress::Rejected,"missing actual MASK subset prevents full union completion");
            }
        }
        check(!rejected.stats().complete&&!validImpostorSimpleAttachmentMainCompletion(selected,rejected.stats())&&
            !rejected.beginFamily(selected,false),"every failed mixed transaction is monotonic and cannot restart");
    }
    Capture proof;check(proof.arm(selected,owned.data(),owned.size()),"fresh full proof validation fixture arms");
    auto changedRanges=owned;changedRanges[0]=changedRanges[1];
    check(!proof.matchesRanges(selected,owned.data(),2)&&!proof.matchesRanges(selected,changedRanges.data(),3),
        "subset or duplicated current proof cannot replace complete frozen union");
    auto zero=selected;zero.sourceAlphaMaskCutoffs[1]=0.f;
    auto negativeZero=zero;negativeZero.sourceAlphaMaskCutoffs[1]=-0.f;
    check(zero.valid()&&negativeZero.valid()&&!sameImpostorSimpleAttachmentMainTicket(zero,negativeZero),
        "genuine zero MASK cutoff retains exact source bits without inferring SIMPLE family");
    auto maximum=selected;maximum.rootFaces={{8,8}};maximum.expectedFaces=16;
    maximum.sourceDraws=8;maximum.sourceRootDraws={{4,4}};maximum.sourceAlphaMaskDrawMask=240;
    maximum.sourceAlphaMaskCutoffs={{0,0,0,0,.5f,.5f,.5f,.5f}};
    std::array<Range,8> maximumRanges{};
    for(unsigned at=0;at<maximumRanges.size();++at) {
        auto& draw=maximumRanges[at];draw=range();draw.drawCookie=701+at;draw.bufferCookie=801;
        draw.attachmentCookie=maximum.attachmentCookies[at%2];draw.first=at*8;draw.last=draw.first+7;
        draw.offset=at*12;draw.count=12;draw.faces=2;
    }
    Capture maximumCapture;check(maximum.valid()&&maximumCapture.arm(maximum,maximumRanges.data(),maximumRanges.size()),
        "mixed roots share original eight total ranges and sixteen owned faces");
    for(bool family:{false,true}) {
        check(maximumCapture.beginFamily(maximum,family),"maximum actual family positively begins");
        for(const auto& draw:maximumRanges)
            if(maximum.rootAlphaMask[draw.attachmentCookie==maximum.attachmentCookies[0]?0:1]==family)
                check(maximumCapture.observe(maximum,draw)==Route::Exclude,"maximum family observes exact once owned intervals");
        check(maximumCapture.finishFamily(maximum,family)==(family?Progress::Complete:Progress::Pending),
            "maximum family closure retains pending-then-complete boundary");
    }
    check(validImpostorSimpleAttachmentMainCompletion(maximum,maximumCapture.stats()),"maximum mixed union retains complete per-root and family proof");
    std::array<Range,9> ninth{};Capture over;
    check(!over.arm(maximum,ninth.data(),ninth.size()),"mixed approval never doubles the shared eight-range bank");
}
static void twoRootCpu() {
    const auto selected=pairedTicket(); const auto owned=cubeRanges();
    check(selected.valid()&&selected.rootCount()==2&&selected.expectedFaces==12&&
        selected.rootFaces==std::array<std::size_t,2>{{6,6}},
        "two six-face cubes own separate exact root identities and twelve faces without raising the per-root eight-face limit");
    Capture observed; auto borrowed=owned;
    check(observed.arm(selected,borrowed.data(),borrowed.size()),
        "two cubes may split their complete face coverage into one merged A draw and two B draws");
    borrowed[1].attachmentCookie=771; borrowed[1].faces=8;
    check(observed.observe(selected,owned[1])==Route::Exclude&&observed.stats().excludedRoots==1&&
        observed.stats().excludedRootFaces==std::array<std::size_t,2>{{0,3}}&&
        observed.stats().excludedRootDraws==std::array<std::size_t,2>{{0,1}},
        "first actual B draw excludes only B's own three faces and freezes ownership before caller mutation");
    auto other=unrelated(); other.bufferCookie=owned[0].bufferCookie; other.first=100; other.last=103; other.offset=100;
    check(observed.observe(selected,other)==Route::Capture&&observed.observe(selected,owned[0])==Route::Exclude&&
        observed.observe(selected,owned[2])==Route::Exclude&&observed.finish(selected),
        "actual B/A/B order completes each cube while preserving disjoint unrelated geometry on the same VBO");
    const auto stats=observed.stats();
    check(validImpostorSimpleAttachmentMainCompletion(selected,stats)&&stats.expected==3&&stats.excluded==3&&
        stats.examined==4&&stats.unrelated==1&&stats.expectedRoots==2&&stats.excludedRoots==2&&
        stats.expectedFaces==12&&stats.excludedFaces==12&&
        stats.expectedRootFaces==std::array<std::size_t,2>{{6,6}}&&stats.excludedRootFaces==stats.expectedRootFaces&&
        stats.excludedRootDraws==std::array<std::size_t,2>{{1,2}}&&!stats.missing&&!stats.unsupported,
        "complete public proof retains exact root-local faces and actual draws rather than only a combined total");
    for(unsigned field=0;field<10;++field) {
        auto changed=selected;
        if(field==0) ++changed.attachmentCookies[0];
        else if(field==1) ++changed.attachmentCookies[1];
        else if(field==2) std::swap(changed.attachmentCookies[0],changed.attachmentCookies[1]);
        else if(field==3) { changed.rootFaces={{5,7}}; }
        else if(field==4) { changed.rootFaces={{7,5}}; }
        else if(field==5) ++changed.mainFrame;
        else if(field==6) ++changed.sourceFrame;
        else if(field==7) ++changed.identity.generation;
        else if(field==8) ++changed.avatarCookie;
        else { changed.attachmentCookies[1]=0; changed.rootFaces[1]=0; changed.expectedFaces=6; }
        Capture invalid;
        check(changed.valid()&&!sameImpostorSimpleAttachmentMainTicket(selected,changed)&&
            invalid.arm(selected,owned.data(),owned.size())&&invalid.observe(changed,owned[0])==Route::Reject&&
            !invalid.finish(selected),
            "root order/lifetime/face allocation, source lineage and main frame stay exact through every physical observation");
    }
    for(unsigned field=0;field<10;++field) {
        auto invalid=selected;
        if(field==0) invalid.attachmentCookies[1]=invalid.attachmentCookies[0];
        else if(field==1) invalid.attachmentCookies[0]=0;
        else if(field==2) invalid.rootFaces[0]=0;
        else if(field==3) invalid.rootFaces[1]=0;
        else if(field==4) { invalid.rootFaces={{9,3}}; }
        else if(field==5) invalid.expectedFaces=11;
        else if(field==6) { invalid.rootFaces={{8,9}}; invalid.expectedFaces=17; }
        else if(field==7) { invalid.attachmentCookies[1]=0; }
        else if(field==8) { invalid.attachmentCookies={}; invalid.rootFaces={}; invalid.expectedFaces=0; }
        else { invalid.attachmentCookies[1]=0; invalid.rootFaces={{0,6}}; invalid.expectedFaces=6; }
        Capture rejected;
        check(!invalid.valid()&&!rejected.arm(invalid,owned.data(),owned.size()),
            "duplicate/hole/zero/missing/oversized/mismatched root face declarations cannot arm exclusion");
    }
    for(unsigned mode=0;mode<9;++mode) {
        auto changed=owned;
        if(mode==0) changed[1].attachmentCookie=771;
        else if(mode==1) { changed[0].attachmentCookie=883; changed[1].attachmentCookie=771; changed[2].attachmentCookie=771; }
        else if(mode==2) changed[1].attachmentCookie=999;
        else if(mode==3) changed[1].attachmentCookie=0;
        else if(mode==4) { changed[1].faces=2; changed[2].faces=4; }
        else if(mode==5) { changed[1].faces=2; changed[2].faces=3; }
        else if(mode==6) { changed[1].faces=4; changed[2].faces=3; }
        else if(mode==7) changed[1].drawCookie=changed[0].drawCookie;
        else { changed[1].bufferCookie=changed[0].bufferCookie; changed[1].first=20; changed[1].last=31; }
        Capture rejected;
        const bool armed=rejected.arm(selected,changed.data(),changed.size());
        if(mode==1 || mode==4) {
            // Same-root-total or different merged grouping is valid only as a
            // new expectation. It cannot accept the previously certified tape.
            check(armed&&rejected.observe(selected,owned[1])==Route::Reject&&!rejected.finish(selected),
                "a changed but individually valid root/grouping expectation cannot reinterpret the original physical draw identity");
        } else check(!armed&&!rejected.stats().complete,
            "A's extra faces never replace missing B faces; foreign/overlapping/repeated owned ranges reject before suppression");
    }
    for(unsigned mode=0;mode<7;++mode) {
        Capture rejected; check(rejected.arm(selected,owned.data(),owned.size()),"two-root physical mutation fixture arms exact original cube ranges");
        auto changed=owned[1];
        if(mode==0) changed.attachmentCookie=771;
        else if(mode==1) changed.attachmentCookie=999;
        else if(mode==2) { changed.attachmentCookie=0; changed.faces=0; }
        else if(mode==3) ++changed.count;
        else if(mode==4) ++changed.bufferCookie;
        else if(mode==5) changed.faces=6;
        check(rejected.observe(selected,changed,mode!=6)==Route::Reject&&!rejected.finish(selected),
            "actual cube draw cannot mutate its certified root, face count, geometry interval or executed-GL witness");
    }
    for(unsigned mode=0;mode<5;++mode) {
        Capture rejected; check(rejected.arm(selected,owned.data(),owned.size()),"missing/duplicate root-closure fixture arms exact cube tape");
        if(mode==0) check(rejected.observe(selected,owned[0])==Route::Exclude&&!rejected.finish(selected)&&
            rejected.stats().excludedRootFaces==std::array<std::size_t,2>{{6,0}},
            "fully observed A cube cannot satisfy a wholly missing B cube");
        else if(mode==1) check(rejected.observe(selected,owned[1])==Route::Exclude&&rejected.observe(selected,owned[2])==Route::Exclude&&
            !rejected.finish(selected)&&rejected.stats().excludedRootFaces==std::array<std::size_t,2>{{0,6}},
            "both observed B draws cannot satisfy a wholly missing A cube");
        else if(mode==2) check(rejected.observe(selected,owned[0])==Route::Exclude&&rejected.observe(selected,owned[1])==Route::Exclude&&
            !rejected.finish(selected),"one three-face B subset never completes the whole second cube");
        else if(mode==3) check(rejected.observe(selected,owned[0])==Route::Exclude&&rejected.observe(selected,owned[0])==Route::Reject&&
            !rejected.finish(selected),"repeated A draw never supplies an additional root or counts its six faces twice");
        else {
            auto foreign=unrelated(); foreign.attachmentCookie=999; foreign.faces=1;
            check(foreign.valid()&&rejected.observe(selected,foreign)==Route::Reject&&!rejected.finish(selected),
                "unlisted third-root ownership cannot masquerade as unrelated disjoint world geometry");
        }
        check(!rejected.stats().complete&&!validImpostorSimpleAttachmentMainCompletion(selected,rejected.stats()),
            "no partial or failed root-local closure becomes a valid final exclusion proof");
    }
    for(unsigned field=0;field<12;++field) {
        auto forged=stats;
        if(field==0) forged.expectedRoots=1;
        else if(field==1) forged.excludedRoots=1;
        else if(field==2) forged.expectedRootFaces={{12,0}};
        else if(field==3) forged.excludedRootFaces={{12,0}};
        else if(field==4) forged.excludedRootDraws={{3,0}};
        else if(field==5) forged.excludedRootDraws={{0,3}};
        else if(field==6) forged.excludedRootDraws={{1,1}};
        else if(field==7) forged.excludedRootDraws={{1,9}};
        else if(field==8) forged.expected=9;
        else if(field==9) forged.examined=3;
        else if(field==10) forged.complete=false;
        else forged.unsupported=1;
        check(!validImpostorSimpleAttachmentMainCompletion(selected,forged),
            "final proof rechecks every root-local face/draw count and combined physical bounds, independent of capture flags");
    }
    auto maximum=selected; maximum.rootFaces={{8,8}}; maximum.expectedFaces=16;
    std::array<Range,8> maximumRanges{};
    for(unsigned at=0;at<maximumRanges.size();++at) {
        auto& value=maximumRanges[at]; value=range(); value.drawCookie=701+at; value.bufferCookie=801;
        value.attachmentCookie=maximum.attachmentCookies[at%2]; value.first=at*8; value.last=value.first+7;
        value.offset=at*12; value.count=12; value.faces=2;
    }
    Capture maximumCapture;
    check(maximum.valid()&&maximumCapture.arm(maximum,maximumRanges.data(),maximumRanges.size()),
        "both eight-face roots share exactly the original eight total exclusion draw slots");
    for(auto at=maximumRanges.size();at>0;--at)
        check(maximumCapture.observe(maximum,maximumRanges[at-1])==Route::Exclude,
            "maximum allowed draw bank still observes each physical root interval exactly once");
    check(maximumCapture.finish(maximum)&&validImpostorSimpleAttachmentMainCompletion(maximum,maximumCapture.stats())&&
        maximumCapture.stats().excludedRootFaces==std::array<std::size_t,2>{{8,8}}&&
        maximumCapture.stats().excludedRootDraws==std::array<std::size_t,2>{{4,4}},
        "maximum sixteen-face closure remains per root and never doubles total draw capacity");
    std::array<Range,9> nine{}; Capture over;
    check(!over.arm(maximum,nine.data(),nine.size()),"two-root approval cannot raise the original eight-total-draw cap");
    auto invalidUnrelated=unrelated(); invalidUnrelated.attachmentCookie=771;
    auto missingOwner=range(); missingOwner.attachmentCookie=0;
    check(!invalidUnrelated.valid()&&!missingOwner.valid()&&unrelated().valid()&&range().valid()&&
        sameImpostorSimpleAttachmentMainRange(owned[1],owned[1])&&!sameImpostorSimpleAttachmentMainRange(owned[0],owned[1]),
        "range validity distinguishes owned root coverage from unrelated zero-face observations and exact range comparison includes root identity");
}
static void cpu() {
    const auto selected=ticket(); const std::array<Range,2> owned{{range(),range(1)}};
    check(selected.valid()&&owned[0].valid()&&sameImpostorSimpleAttachmentMainTicket(selected,selected),
        "exact borrowed main/source/root metadata is portable; CPU fixture claims no native image publication");
    Capture observed; auto borrowed=owned;
    check(observed.arm(selected,borrowed.data(),borrowed.size()),"one approved root may own two independently observed nonoverlapping actual main SIMPLE intervals");
    borrowed[0].count=99; auto other=unrelated();
    check(observed.observe(selected,other)==Route::Capture&&observed.observe(selected,owned[1])==Route::Exclude&&
        observed.observe(selected,owned[0])==Route::Exclude&&observed.finish(selected),
        "unrelated main geometry remains captured while each actual atlas-owned interval is excluded exactly once");
    const auto stats=observed.stats();
    check(stats.complete&&stats.examined==3&&stats.excluded==2&&stats.unrelated==1&&stats.expected==2&&
        stats.excludedFaces==2&&stats.expectedFaces==2&&!stats.missing&&!stats.unsupported&&
        stats.expectedRoots==1&&stats.excludedRoots==1&&stats.expectedRootFaces==std::array<std::size_t,2>{{2,0}}&&
        stats.excludedRootFaces==stats.expectedRootFaces&&stats.excludedRootDraws==std::array<std::size_t,2>{{2,0}}&&
        validImpostorSimpleAttachmentMainCompletion(selected,stats),
        "complete exclusion closure witnesses exact physical draw and face census without blanket root/buffer suppression");
    check(!observed.finish(selected)&&!observed.stats().complete,"closed main exclusion cannot be finalized or reused twice");
    for(unsigned field=0;field<9;++field) {
        auto changed=selected;
        switch(field) {
        case 0: ++changed.mainFrame; break; case 1: ++changed.sourceFrame; break;
        case 2: ++changed.identity.avatar; break; case 3: ++changed.identity.resource; break;
        case 4: ++changed.identity.generation; break; case 5: ++changed.identity.backend; break;
        case 6: ++changed.avatarCookie; break; case 7: ++changed.attachmentCookies[0]; break;
        default: ++changed.expectedFaces; break;
        }
        Capture rejected; check(rejected.arm(selected,owned.data(),owned.size())&&!sameImpostorSimpleAttachmentMainTicket(selected,changed)&&
            rejected.observe(changed,owned[0])==Route::Reject&&!rejected.finish(selected)&&!rejected.stats().complete,
            "changed main/source frame, UUID lineage/generation/backend, lifetime/root or source-face metadata revokes complete native capture");
    }
    for(unsigned field=0;field<7;++field) {
        auto invalid=selected;
        if(field==0) invalid.mainFrame=0; else if(field==1) invalid.mainFrame=invalidCompletion;
        else if(field==2) invalid.sourceFrame=0; else if(field==3) invalid.sourceFrame=selected.mainFrame+1;
        else if(field==4) invalid.avatarCookie=0; else if(field==5) invalid.attachmentCookies[0]=0; else invalid.expectedFaces=0;
        Capture rejected; check(!invalid.valid()&&!rejected.arm(invalid,owned.data(),owned.size())&&!rejected.stats().complete,
            "missing/future/exhausted exact source/root ticket cannot arm main exclusion");
    }
    for(unsigned field=0;field<7;++field) {
        auto changed=owned[0];
        if(field==0) ++changed.bufferCookie; else if(field==1) ++changed.first; else if(field==2) ++changed.last;
        else if(field==3) ++changed.offset; else if(field==4) changed.count=3; else if(field==5) changed.faces=0; else changed.count=0;
        Capture rejected; check(rejected.arm(selected,owned.data(),owned.size())&&rejected.observe(selected,changed)==Route::Reject&&
            !rejected.finish(selected),"known draw identity cannot mutate its VBO/index/vertex interval or face census after admission");
    }
    for(unsigned mode=0;mode<3;++mode) {
        auto foreign=unrelated(); foreign.bufferCookie=owned[0].bufferCookie;
        if(mode==0) { foreign.first=100; foreign.last=103; foreign.offset=owned[0].offset; }
        else if(mode==1) { foreign.first=owned[0].first; foreign.last=owned[0].last; foreign.offset=100; }
        else { foreign.first=2; foreign.last=5; foreign.offset=4; }
        Capture rejected; check(rejected.arm(selected,owned.data(),owned.size())&&rejected.observe(selected,foreign)==Route::Reject&&
            rejected.stats().unsupported==1&&!rejected.finish(selected),
            "foreign/mixed same-buffer index-only, vertex-only or partial overlapping draw cannot be silently removed or captured");
    }
    Capture shared; check(shared.arm(selected,owned.data(),owned.size()),"disjoint same-buffer world geometry fixture arms");
    auto disjoint=unrelated(); disjoint.bufferCookie=owned[0].bufferCookie; disjoint.first=8; disjoint.last=11; disjoint.offset=12;
    check(shared.observe(selected,disjoint)==Route::Capture&&shared.observe(selected,owned[0])==Route::Exclude&&
        shared.observe(selected,owned[1])==Route::Exclude&&shared.finish(selected),
        "VBO sharing alone never excludes unrelated world geometry with disjoint actual vertex and index intervals");
    for(unsigned mode=0;mode<4;++mode) {
        Capture rejected; check(rejected.arm(selected,owned.data(),owned.size()),"main exclusion chronology negative arms");
        if(mode==0) check(!rejected.finish(selected)&&rejected.stats().missing==2,"all missing approved root draws fail closure");
        else if(mode==1) check(rejected.observe(selected,owned[0])==Route::Exclude&&!rejected.finish(selected)&&rejected.stats().missing==1,
            "a supported root subset never certifies whole attachment exclusion");
        else if(mode==2) check(rejected.observe(selected,owned[0])==Route::Exclude&&rejected.observe(selected,owned[0])==Route::Reject&&
            !rejected.finish(selected),"duplicate actual root observation fails instead of excluding its geometry twice");
        else check(rejected.observe(selected,owned[0],false)==Route::Reject&&!rejected.finish(selected),
            "unexecuted/skipped GL draw cannot authorize native suppression");
        check(!rejected.stats().complete&&rejected.observe(selected,other)==Route::Reject,
            "a failed/partial exclusion route cannot resume by capturing later unrelated geometry");
    }
    for(unsigned mode=0;mode<6;++mode) {
        Capture rejected; auto bad=owned;
        if(mode==0) bad[1]=bad[0];
        else if(mode==1) { bad[1].drawCookie=999; bad[1].first=2; bad[1].last=5; }
        else if(mode==2) bad[1].offset=3;
        else if(mode==3) bad[0].faces=0;
        else if(mode==4) bad[1].faces=2;
        else bad[0].count=4;
        check(!rejected.arm(selected,bad.data(),bad.size())&&!rejected.stats().complete,
            "overlapping/duplicate/missing/mismatched root face coverage refuses before excluding any main draw");
    }
    Capture absent,empty,tooMany; std::array<Range,9> ninth{};
    check(!absent.arm(selected,nullptr,2)&&!empty.arm(selected,owned.data(),0)&&!tooMany.arm(selected,ninth.data(),ninth.size()),
        "missing/empty/oversized exclusion interval banks never arm");
    Capture merged; auto mergedRange=range(); mergedRange.faces=3; const auto mergedTicket=ticket(3);
    check(merged.arm(mergedTicket,&mergedRange,1)&&merged.observe(mergedTicket,mergedRange)==Route::Exclude&&merged.finish(mergedTicket)&&
        merged.stats().excludedFaces==3,"one actual merged SIMPLE draw may certify exactly three approved faces without relying on stale face draw-info pointers");
    Capture late; check(late.arm(selected,owned.data(),owned.size())&&late.observe(selected,owned[0])==Route::Exclude&&
        late.observe(selected,owned[1])==Route::Exclude,"final ticket-change fixture observes complete prior source ranges");
    auto stale=selected; ++stale.identity.generation;
    check(!late.finish(stale)&&!late.stats().complete,"changed source generation after last physical draw fails final closure");
    auto maskTicket=selected; maskTicket.alphaMask=true;
    Capture mask,wrongPool,changedPool;
    check(maskTicket.valid()&&!sameImpostorSimpleAttachmentMainTicket(maskTicket,selected)&&
        mask.arm(maskTicket,owned.data(),owned.size())&&mask.observe(maskTicket,owned[0])==Route::Exclude&&
        mask.observe(maskTicket,owned[1])==Route::Exclude&&mask.finish(maskTicket),
        "the mask collector closes a complete homogeneous set with its own frozen physical-family ticket");
    check(wrongPool.arm(maskTicket,owned.data(),owned.size())&&wrongPool.observe(selected,owned[0])==Route::Reject&&
        !wrongPool.finish(maskTicket),"SIMPLE collector cannot spend the otherwise identical mask-family ticket");
    check(changedPool.arm(maskTicket,owned.data(),owned.size())&&changedPool.observe(maskTicket,owned[0])==Route::Exclude&&
        changedPool.observe(maskTicket,owned[1])==Route::Exclude&&!changedPool.finish(selected),
        "a family change after the final observed draw cannot complete native attachment exclusion");
    twoRootCpu();
    mixedCpu();
    std::cout<<"[PASS] Static SIMPLE main exclusion CPU="<<checks<<" devices=0 GLContexts=0 actualNativeLeaseClaim=0"
        <<" twoRootFaceClosure=1 sharedEightDrawCap=1 unrelatedDisjointCapture=1"<<std::endl;
}
}
int main() {
    try { impostor_simple_attachment_main_test::cpu(); return 0; }
    catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<std::endl; return 1; }
}
