// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_impostor_continuous_policy.h"
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <type_traits>

namespace continuous_policy_test
{
using namespace firedodo_native;
unsigned checks=0;
void check(bool condition,const char* label) { ++checks;if(!condition)throw std::runtime_error(label); }
ImpostorRegistryUuid uuid(unsigned tag) {
    ImpostorRegistryUuid result{};result[0]=static_cast<std::uint8_t>(tag);
    result[1]=static_cast<std::uint8_t>(tag>>8);result[15]=0x73;return result;
}
ImpostorContinuousCandidate candidate(unsigned tag) { return {uuid(tag),std::uintptr_t(1000+tag),true,true,true,true}; }
ImpostorContinuousConfig frameOnlyConfig() {
    ImpostorContinuousConfig config;config.minMillisecondsBetweenAttempts=0;return config;
}
ImpostorRegistryEntry observe(NativeImpostorRegistry& registry,const ImpostorContinuousCandidate& c) {
    const auto result=registry.observe(c.uuid,c.lifetimeCookie);
    check(result.accepted() && result.current.valid(),"ordinary registry owns each exact candidate incarnation");
    return result.current;
}
void basicsAndFairness() {
    static_assert(!std::is_copy_constructible<NativeImpostorContinuousPolicy>::value,"active source claim cannot be duplicated");
    static_assert(!std::is_move_constructible<NativeImpostorContinuousPolicy>::value,"borrowed policy lifetime remains stable");
    NativeImpostorContinuousPolicy policy(frameOnlyConfig());NativeImpostorRegistry registry;
    std::array<ImpostorContinuousCandidate,3> candidates{candidate(1),candidate(2),candidate(3)};
    for(const auto& c:candidates)observe(registry,c);
    check(policy.valid() && policy.size()==0 && policy.config().maxSourcesPerFrame==1 &&
        policy.config().minFrameSpacing==2 && policy.config().failureCooldownFrames==30 &&
        ImpostorContinuousConfig{}.minMillisecondsBetweenAttempts==100,
        "production defaults bound source starts independently of stock update frequency");
    std::array<unsigned,3> submitted{};
    for(Id frame=1;frame<=18;++frame) {
        std::rotate(candidates.begin(),candidates.begin()+1,candidates.end());
        check(policy.prepareFrame(frame,71,true,false,0,candidates.data(),candidates.size()),"complete dirty roster prepares a real frame");
        unsigned selected=0;
        for(const auto& c:candidates)if(policy.selected(c.uuid,c.lifetimeCookie)) {
            ++selected;auto before=registry.find(c.uuid,c.lifetimeCookie);
            const auto dirty=registry.dirty(c.uuid,c.lifetimeCookie);
            check(dirty.accepted() && dirty.current.generation>before.generation,"ordinary source regeneration advances only registry generation");
            check(!policy.beginSource(registry,before).valid(),"pre-generation identity cannot claim the actual post-dirty source");
            const auto token=policy.beginSource(registry,dirty.current);
            check(token.valid() && token.frame==frame && token.backend==71 && sameImpostorContinuousEntry(token.entry,dirty.current),
                "source claim binds current full registry identity and source frame");
            check(!policy.selected(c.uuid,c.lifetimeCookie) && !policy.beginSource(registry,dirty.current).valid(),
                "selected avatar cannot capture twice in one frame even when its generation changes");
            auto forged=token;++forged.serial;
            check(!policy.finish(forged,ImpostorContinuousOutcome::Submitted) && policy.hasActiveSource(),"foreign serial cannot complete or cancel the actual source");
            check(policy.finish(token,ImpostorContinuousOutcome::Submitted) && !policy.hasActiveSource() &&
                !policy.finish(token,ImpostorContinuousOutcome::Submitted),"one exact source result consumes its claim once");
            ++submitted[c.uuid[0]-1];
        }
        check(selected==(frame%2?1u:0u) && policy.stats().attempted==selected && policy.stats().submitted==selected,
            "global two-frame spacing retains one source per permitted frame without mutating stock classification");
        check(!policy.prepareFrame(frame,71,true,false,0,candidates.data(),candidates.size()),"re-preparing the same frame cannot replenish a budget");
    }
    check(submitted==std::array<unsigned,3>{3,3,3},"rotating traversal and repeated dirty early avatars do not starve any of three avatars");
}
void manyAvatarFairness() {
    auto config=frameOnlyConfig();config.maxTracked=64;
    NativeImpostorContinuousPolicy policy(config);NativeImpostorRegistry registry(64);
    std::array<ImpostorContinuousCandidate,64> candidates{};std::array<unsigned,64> counts{};
    for(unsigned at=0;at<candidates.size();++at) { candidates[at]=candidate(at+1);observe(registry,candidates[at]); }
    for(Id frame=1;frame<=128;++frame) {
        std::rotate(candidates.begin(),candidates.begin()+7,candidates.end());
        check(policy.prepareFrame(frame,72,true,false,0,candidates.data(),candidates.size()),"large stock-dirty roster remains bounded and prepareable");
        for(const auto& c:candidates)if(policy.selected(c.uuid,c.lifetimeCookie)) {
            const auto token=policy.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
            check(token.valid() && policy.finish(token,ImpostorContinuousOutcome::Submitted),"one large-roster source receives exact native admission");
            ++counts[c.uuid[0]-1];
        }
    }
    for(auto count:counts)check(count==1,"every one of 64 continuously dirty avatars gets one turn before another turn repeats");
}
void physicalCadence() {
    NativeImpostorContinuousPolicy policy;NativeImpostorRegistry registry;auto c=candidate(1);observe(registry,c);
    unsigned attempts=0;
    // Many stock frames during a short wall interval cannot multiply expensive
    // source readback/creation work. This is independent of render FPS.
    for(Id frame=1;frame<=1000;++frame) {
        check(policy.prepareFrame(frame,81,true,false,0,&c,1,frame/100),"high-FPS roster uses an actual monotonic millisecond observation");
        if(policy.selected(c.uuid,c.lifetimeCookie)) {
            const auto token=policy.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
            check(token.valid() && policy.finish(token,ImpostorContinuousOutcome::Submitted),"physical cadence allows a bounded actual source attempt");
            ++attempts;
        }
    }
    check(attempts==1,"1000 stock frames in ten milliseconds still admit only one expensive source");
    check(policy.prepareFrame(1001,81,true,false,0,&c,1,100) && policy.selected(c.uuid,c.lifetimeCookie),"a full 100 ms unlocks the next native source opportunity");
    auto token=policy.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
    check(token.valid() && policy.finish(token,ImpostorContinuousOutcome::Submitted),"second physical source binds the later wall timestamp");
    check(policy.prepareFrame(1002,82,true,false,0,&c,1,101) && policy.stats().selected==0,
        "backend change cannot replenish the global frame or physical-work allowance");
    policy.reset();
    check(policy.prepareFrame(1003,82,true,false,0,&c,1,199) && policy.stats().timeBlocked==1 && policy.stats().selected==0,
        "explicit reset cannot create a physical-work burst before 100 ms");
    check(policy.prepareFrame(1004,82,true,false,0,&c,1,200) && policy.selected(c.uuid,c.lifetimeCookie),"physical allowance survives reset without staying permanently blocked");
    token=policy.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
    check(token.valid() && policy.finish(token,ImpostorContinuousOutcome::Submitted),"fresh backend submits only at a real elapsed interval");
    check(policy.prepareFrame(1005,82,true,false,0,&c,1,199) && policy.stats().clockRegressed==1 && policy.stats().selected==0,
        "backwards wall clock never underflows into an unlimited elapsed-time allowance");
    check(policy.prepareFrame(1006,82,true,false,0,&c,1,299) && policy.stats().timeBlocked==1 && policy.stats().selected==0,
        "a later high-water clock still needs the full source interval");
    check(policy.prepareFrame(1007,82,true,false,0,&c,1,300) && policy.selected(c.uuid,c.lifetimeCookie),"monotonic recovery permits the next spaced source");
    token=policy.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
    check(token.valid() && policy.finish(token,ImpostorContinuousOutcome::Submitted),"recovered source retains actual token ownership");
    check(policy.prepareFrame(1008,82,false,false,0,&c,1,350) && policy.prepareFrame(1009,82,true,false,0,&c,1,351) &&
        policy.stats().timeBlocked==1 && policy.stats().selected==0,"feature toggles cannot turn a 51 ms interval into fresh physical budget");
    NativeImpostorContinuousPolicy sustained;NativeImpostorRegistry sustainedRegistry;observe(sustainedRegistry,c);
    unsigned sources=0;Id previous=0;
    for(Id frame=1;frame<=1000;++frame) {
        const Id milliseconds=frame*10;
        check(sustained.prepareFrame(frame,83,true,false,0,&c,1,milliseconds),"100 FPS simulated source roster remains valid");
        if(sustained.selected(c.uuid,c.lifetimeCookie)) {
            check(!sources || milliseconds-previous>=100,"each expensive source respects physical 10 Hz ceiling independently of FPS");
            previous=milliseconds;++sources;
            token=sustained.beginSource(sustainedRegistry,sustainedRegistry.find(c.uuid,c.lifetimeCookie));
            check(token.valid() && sustained.finish(token,ImpostorContinuousOutcome::Submitted),"spaced source has independent exact registry ownership");
        }
    }
    check(sources==100,"ten simulated seconds at 100 FPS submit one hundred sources rather than five hundred");
    check(!sustained.prepareFrame(1001,83,true,false,0,&c,1,invalidCompletion),"invalid maximum clock value rejects without arithmetic wrap");
}
void selectedSourceNeverExecutes() {
    std::array<ImpostorContinuousCandidate,3> candidates{candidate(1),candidate(2),candidate(3)};
    NativeImpostorContinuousPolicy spaced(frameOnlyConfig());std::array<unsigned,3> selected{};
    // The ordinary source generator may exit before the collector is called.
    // Shadow preparation has already occurred, so selection alone must spend
    // its frame/time allowance and age fairness, with no source token minted.
    for(Id frame=1;frame<=18;++frame) {
        std::rotate(candidates.begin(),candidates.begin()+1,candidates.end());
        check(spaced.prepareFrame(frame,84,true,false,0,candidates.data(),candidates.size()),"unexecuted source still prepares a complete current roster");
        unsigned admitted=0;
        for(const auto& c:candidates)if(spaced.selected(c.uuid,c.lifetimeCookie)) { ++admitted;++selected[c.uuid[0]-1]; }
        check(admitted==(frame%2?1u:0u) && spaced.stats().attempted==0 && !spaced.hasActiveSource(),
            "selection without beginSource is capped to one batch per two frames");
        spaced.endFrame();
        check(spaced.stats().attempted==0 && spaced.stats().abandoned==0,"unused selection is not an unfinished source callback or a retry refund");
    }
    check(selected==std::array<unsigned,3>{3,3,3},"skipped source callbacks preserve round-robin fairness across changing traversal order");
    NativeImpostorContinuousPolicy physical;unsigned admissions=0;
    for(Id frame=1;frame<=1000;++frame) {
        std::rotate(candidates.begin(),candidates.begin()+1,candidates.end());
        check(physical.prepareFrame(frame,85,true,false,0,candidates.data(),candidates.size(),frame/100),"pre-collector early exit still observes monotonic wall time");
        admissions+=static_cast<unsigned>(physical.stats().selected);
        check(physical.stats().attempted==0 && physical.stats().cooldownBlocked==0,"missing collector consumes admission without inventing failure callbacks");
        physical.endFrame();
    }
    check(admissions==1,"1000 frames in ten milliseconds permit only one shadow preparation even when no source executes");
    check(physical.prepareFrame(1001,85,true,false,0,candidates.data(),candidates.size(),100) &&
        physical.selected(uuid(2),1002) && physical.stats().attempted==0,"100 ms permits the next fair avatar despite the previous callback never executing");
    physical.endFrame();
    check(physical.prepareFrame(1002,85,true,false,0,candidates.data(),candidates.size(),200) &&
        physical.stats().selected==0 && physical.stats().spacingBlocked==1,"a full physical interval does not refund the second frame of an unused selection");
    check(physical.prepareFrame(1003,85,true,false,0,candidates.data(),candidates.size(),200) &&
        physical.selected(uuid(3),1003),"both time and frame gates open the next skipped callback fairly");
    physical.endFrame();physical.reset();
    check(physical.prepareFrame(1004,86,true,false,0,candidates.data(),candidates.size(),250) &&
        physical.stats().spacingBlocked==1 && physical.stats().selected==0,"reset and backend replacement cannot refund a selected unused frame");
    check(physical.prepareFrame(1005,86,true,false,0,candidates.data(),candidates.size(),299) &&
        physical.stats().timeBlocked==1 && physical.stats().selected==0,"reset and backend replacement preserve the unused selection's physical allowance");
    check(physical.prepareFrame(1006,86,true,false,0,candidates.data(),candidates.size(),300) && physical.stats().selected==1 &&
        physical.stats().attempted==0,"reservation-only admission resumes after the complete physical interval");
}
void eligibilityAndBackpressure() {
    for(unsigned flags=0;flags<16;++flags) {
        NativeImpostorContinuousPolicy policy(frameOnlyConfig());NativeImpostorRegistry registry;auto c=candidate(1);
        c.visible=(flags&1)!=0;c.natural=(flags&2)!=0;c.dirty=(flags&4)!=0;c.supported=(flags&8)!=0;
        observe(registry,c);
        check(policy.prepareFrame(1,8,true,false,0,&c,1) && policy.selected(c.uuid,c.lifetimeCookie)==(flags==15),
            "only visible natural work-needed source-policy-approved candidates are eligible");
    }
    NativeImpostorContinuousPolicy ordinary(frameOnlyConfig());auto catchup=candidate(1);
    const bool stockDirty=false,nativeMiss=true;catchup.dirty=stockDirty||nativeMiss;
    check(ordinary.prepareFrame(1,8,true,false,0,&catchup,1) && ordinary.selected(catchup.uuid,catchup.lifetimeCookie),
        "a current native cache miss may request bounded ordinary regeneration without overriding stock dirty state");
    auto config=frameOnlyConfig();config.maxSourcesPerFrame=2;config.minFrameSpacing=0;
    NativeImpostorContinuousPolicy policy(config);NativeImpostorRegistry registry;
    std::array<ImpostorContinuousCandidate,3> candidates{candidate(1),candidate(2),candidate(3)};
    for(const auto& c:candidates)observe(registry,c);
    check(policy.prepareFrame(1,11,true,true,0,candidates.data(),3) && policy.stats().selected==0 && policy.stats().exclusiveBlocked==1,
        "manual diagnostics retain exclusive source ownership without destroying continuous fairness history");
    check(policy.prepareFrame(2,11,true,false,4,candidates.data(),3) && policy.stats().selected==0 && policy.stats().pendingBlocked==1,
        "full actual cache pending quota refuses all extra sources");
    check(policy.prepareFrame(3,11,true,false,3,candidates.data(),3) && policy.stats().selected==1,"one remaining pending slot cannot reserve two sources");
    check(policy.prepareFrame(4,11,true,false,2,candidates.data(),3) && policy.stats().selected==2,"two remaining cache slots reserve exactly two candidates");
    std::array<ImpostorRegistryEntry,2> selected{};std::size_t count=0;
    for(const auto& c:candidates)if(policy.selected(c.uuid,c.lifetimeCookie))selected[count++]=registry.find(c.uuid,c.lifetimeCookie);
    check(count==2,"complete selected identities remain distinct despite previous reservations not executing");
    const auto first=policy.beginSource(registry,selected[0]);
    check(first.valid() && !policy.beginSource(registry,selected[1]).valid(),"the synchronous GL collector has only one active source claim");
    check(policy.finish(first,ImpostorContinuousOutcome::Submitted),"first asynchronous producer submission releases only synchronous admission");
    const auto second=policy.beginSource(registry,selected[1]);
    check(second.valid() && policy.finish(second,ImpostorContinuousOutcome::Submitted) && policy.stats().submitted==2,
        "another selected avatar may submit while earlier GPU ownership belongs to the cache");
    auto original=candidates[0];
    check(policy.prepareFrame(5,11,true,false,0,&original,1),"caller-owned candidate starts a fresh frame");
    original.uuid={};original.lifetimeCookie=0;
    check(policy.selected(candidates[0].uuid,candidates[0].lifetimeCookie),"later caller mutation cannot change an admitted UUID/lifetime copy");
}
void cooldownAndAbandonment() {
    auto config=frameOnlyConfig();config.minFrameSpacing=0;
    NativeImpostorContinuousPolicy policy(config);NativeImpostorRegistry registry;auto c=candidate(1);observe(registry,c);
    check(policy.prepareFrame(1,31,true,false,0,&c,1),"failure test begins supported current source");
    auto token=policy.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
    check(token.valid() && policy.finish(token,ImpostorContinuousOutcome::Rejected) && policy.stats().rejected==1,"actual capture rejection starts only a per-avatar cooldown");
    for(Id frame=2;frame<31;++frame)check(policy.prepareFrame(frame,31,true,false,0,&c,1) && policy.stats().selected==0 && policy.stats().cooldownBlocked==1,
        "unsupported transient source cannot hammer material readback on every frame");
    check(policy.prepareFrame(31,31,true,false,0,&c,1) && policy.selected(c.uuid,c.lifetimeCookie),"source-policy or appearance changes may retry after finite cooldown");
    token=policy.beginSource(registry,registry.dirty(c.uuid,c.lifetimeCookie).current);
    check(token.valid() && policy.finish(token,ImpostorContinuousOutcome::Deferred),"temporary cache backpressure is not a permanent source failure");
    check(policy.prepareFrame(32,31,true,false,0,&c,1) && policy.selected(c.uuid,c.lifetimeCookie),"deferred current source has no 30-frame failure penalty");
    token=policy.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
    check(token.valid() && policy.prepareFrame(33,31,true,false,0,&c,1) && !policy.hasActiveSource() &&
        policy.stats().abandoned==1 && policy.stats().cooldownBlocked==1 && !policy.finish(token,ImpostorContinuousOutcome::Submitted),
        "unfinished callback is revoked on next frame and cannot leave an active source forever");
    check(policy.prepareFrame(62,31,true,false,0,&c,1) && policy.selected(c.uuid,c.lifetimeCookie),"abandoned source's own frame anchors cooldown without overflow");
    token=policy.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));policy.endFrame();
    check(token.valid() && !policy.hasActiveSource() && !policy.selected(c.uuid,c.lifetimeCookie) &&
        !policy.finish(token,ImpostorContinuousOutcome::Submitted) && policy.stats().abandoned==1,"end-of-scope cancellation revokes source and unused selection authority");
}
void lifecycleAndTokenOwnership() {
    auto config=frameOnlyConfig();config.minFrameSpacing=0;config.failureCooldownFrames=0;
    NativeImpostorContinuousPolicy policy(config);NativeImpostorRegistry registry;auto c=candidate(7);observe(registry,c);
    check(policy.prepareFrame(1,41,true,false,0,&c,1),"current incarnation is selected before capture");
    const auto first=policy.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
    registry.dirty(c.uuid,c.lifetimeCookie);
    check(first.valid() && !policy.finish(first,ImpostorContinuousOutcome::Submitted) && policy.stats().invalidated==1,
        "a concurrent actual appearance/generation change revokes even an otherwise valid source token");
    check(policy.prepareFrame(2,41,true,false,0,&c,1),"dirty generation can be selected on later ordinary opportunity");
    const auto second=policy.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
    check(!policy.forget(c.uuid,c.lifetimeCookie+1) && policy.hasActiveSource(),"late foreign-lifetime destruction cannot cancel a live source");
    check(policy.forget(c.uuid,c.lifetimeCookie) && !policy.hasActiveSource() && policy.size()==0 &&
        !policy.finish(second,ImpostorContinuousOutcome::Submitted) && registry.find(c.uuid,c.lifetimeCookie).valid(),
        "avatar departure revokes admission but leaves registry and GPU destruction to their existing owners");
    const auto old=c;c.lifetimeCookie+=100;const auto replacement=registry.observe(c.uuid,c.lifetimeCookie);
    check(replacement.status==ImpostorRegistryStatus::Replaced && policy.prepareFrame(3,41,true,false,0,&c,1),"new UUID incarnation receives a fresh registry stamp");
    auto token=policy.beginSource(registry,replacement.current);
    check(token.valid() && !policy.forget(old.uuid,old.lifetimeCookie) && policy.hasActiveSource(),"old lifecycle events cannot erase replacement admission");
    registry.erase(c.uuid,c.lifetimeCookie);
    check(!policy.finish(token,ImpostorContinuousOutcome::Submitted) && policy.stats().invalidated==1,"actual registry erasure invalidates a matching borrowed source");
    observe(registry,c);
    check(policy.prepareFrame(4,41,true,false,0,&c,1),"new source after departed registry incarnation remains explicit");
    token=policy.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
    check(policy.prepareFrame(5,41,false,false,0,&c,1) && policy.size()==0 && !policy.hasActiveSource() &&
        !policy.finish(token,ImpostorContinuousOutcome::Submitted),"disabling automatic capture revokes all borrowed source permission");
    check(!policy.prepareFrame(5,42,true,false,0,&c,1),"disable and backend replacement cannot replenish same-frame capture allowance");
    check(policy.prepareFrame(6,42,true,false,0,&c,1),"new backend can plan a new frame with existing current registry identity");
    const auto next=policy.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
    check(next.valid() && next.backend==42 && next.serial!=token.serial && !policy.finish(token,ImpostorContinuousOutcome::Submitted) &&
        policy.finish(next,ImpostorContinuousOutcome::Submitted),"backend restart and disable do not recycle old callback tokens");
    NativeImpostorContinuousPolicy foreign(config);
    check(policy.prepareFrame(7,42,true,false,0,&c,1) && foreign.prepareFrame(7,42,true,false,0,&c,1),"two independent policy lifetimes can observe the same fixture");
    const auto own=policy.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
    const auto other=foreign.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
    check(own.valid() && other.valid() && !policy.finish(other,ImpostorContinuousOutcome::Submitted) && policy.hasActiveSource() &&
        policy.finish(own,ImpostorContinuousOutcome::Submitted),"foreign policy token cannot complete an identical frame/avatar/backend source");
    NativeImpostorContinuousPolicy equalA(config),equalB(config);
    check(equalA.prepareFrame(7,42,true,false,0,&c,1) && equalB.prepareFrame(7,42,true,false,0,&c,1),"independent owners may have the same local serial counter");
    const auto sameA=equalA.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
    const auto sameB=equalB.beginSource(registry,registry.find(c.uuid,c.lifetimeCookie));
    check(sameA.valid() && sameB.valid() && sameA.serial==sameB.serial && sameA.frame==sameB.frame &&
        sameA.backend==sameB.backend && sameImpostorContinuousEntry(sameA.entry,sameB.entry) &&
        !equalA.finish(sameB,ImpostorContinuousOutcome::Submitted) && equalA.hasActiveSource(),
        "policy lifetime discriminates foreign source even when every native identity and local serial matches");
    for(unsigned mutation=0;mutation<9;++mutation) {
        auto wrong=sameA;
        switch(mutation) { case 0:++wrong.serial;break;case 1:++wrong.frame;break;case 2:++wrong.backend;break;
        case 3:++wrong.entry.uuid[0];break;case 4:++wrong.entry.lifetimeCookie;break;case 5:++wrong.entry.avatar;break;
        case 6:++wrong.entry.resource;break;case 7:++wrong.entry.generation;break;default:++wrong.policyCookie;break; }
        check(!equalA.finish(wrong,ImpostorContinuousOutcome::Submitted) && equalA.hasActiveSource(),"every independently altered source-token owner or native identity field is refused atomically");
    }
    check(equalA.finish(sameA,ImpostorContinuousOutcome::Submitted) && equalB.finish(sameB,ImpostorContinuousOutcome::Submitted),"only each original full owner token completes its own source");
    policy.reset();
    check(policy.size()==0 && !policy.hasActiveSource() && !policy.selected(c.uuid,c.lifetimeCookie) &&
        !policy.prepareFrame(7,42,true,false,0,&c,1),"explicit reset clears work without rewinding same-frame or token authority");
}
void malformedAndCapacity() {
    for(unsigned mutation=0;mutation<7;++mutation) {
        ImpostorContinuousConfig bad;
        switch(mutation) { case 0:bad.maxTracked=0;break;case 1:bad.maxTracked=257;break;
        case 2:bad.maxSourcesPerFrame=0;break;case 3:bad.maxSourcesPerFrame=5;break;
        case 4:bad.maxPending=0;break;case 5:bad.failureCooldownFrames=1000001;break;default:bad.minMillisecondsBetweenAttempts=1000001;break; }
        NativeImpostorContinuousPolicy policy(bad);auto c=candidate(1);
        check(!policy.valid() && !policy.prepareFrame(1,1,true,false,0,&c,1) && !policy.selected(c.uuid,c.lifetimeCookie),"malformed configuration never allocates, indexes or grants source permission");
    }
    NativeImpostorContinuousPolicy policy(frameOnlyConfig());auto a=candidate(1),b=candidate(2);
    std::array<ImpostorContinuousCandidate,3> duplicate{a,a,b};
    check(policy.prepareFrame(1,3,true,false,0,duplicate.data(),3) && !policy.selected(a.uuid,a.lifetimeCookie) &&
        policy.selected(b.uuid,b.lifetimeCookie) && policy.stats().duplicates==1,"duplicate full UUID observations refuse both copies and preserve unrelated work");
    duplicate[1].lifetimeCookie+=1;
    check(policy.prepareFrame(2,3,true,false,0,duplicate.data(),3) && !policy.selected(a.uuid,a.lifetimeCookie) &&
        !policy.selected(a.uuid,duplicate[1].lifetimeCookie),"two claimed lifetimes in one batch cannot pick authority by traversal order");
    check(!policy.prepareFrame(0,3,true,false,0,&a,1) && !policy.prepareFrame(invalidCompletion,3,true,false,0,&a,1) &&
        !policy.prepareFrame(3,3,true,false,0,nullptr,1) && !policy.prepareFrame(3,3,true,false,0,&a,NativeImpostorContinuousPolicy::maxCandidates+1),
        "invalid frame, null batch and excessive count reject before borrowed array access");
    check(!policy.prepareFrame(3,0,true,false,0,&a,1) && !policy.prepareFrame(4,invalidCompletion,true,false,0,&a,1),"invalid backend cannot retain earlier selection");
    auto config=frameOnlyConfig();config.maxTracked=2;config.maxPending=2;config.minFrameSpacing=0;
    NativeImpostorContinuousPolicy bounded(config);
    std::array<ImpostorContinuousCandidate,3> candidates{a,b,candidate(3)};
    check(bounded.prepareFrame(1,4,true,false,0,candidates.data(),3) && bounded.size()==2 && bounded.stats().capacityBlocked==1,
        "tracking respects existing registry-scale capacity without unbounded per-avatar allocations");
    check(bounded.prepareFrame(2,4,true,false,0,&candidates[2],1) && bounded.size()==2 &&
        bounded.selected(candidates[2].uuid,candidates[2].lifetimeCookie),"obsolete roster observations can be evicted for a newly visible avatar");
    NativeImpostorContinuousPolicy changed(frameOnlyConfig());
    check(changed.prepareFrame(1,4,true,false,0,&a,1),"current lifetime begins a retained observation");
    ++a.lifetimeCookie;
    check(changed.prepareFrame(2,4,true,false,0,&a,1) && changed.stats().replaced==1 &&
        !changed.selected(a.uuid,a.lifetimeCookie) && changed.stats().spacingBlocked==1,"new lifetime replaces avatar history without refunding global selection admission");
    check(changed.prepareFrame(3,4,true,false,0,&a,1) && changed.selected(a.uuid,a.lifetimeCookie),
        "same UUID's new lifetime receives fresh fairness and cooldown history after global spacing");
}
}
int main() {
    try {
        continuous_policy_test::basicsAndFairness();continuous_policy_test::manyAvatarFairness();continuous_policy_test::physicalCadence();
        continuous_policy_test::selectedSourceNeverExecutes();
        continuous_policy_test::eligibilityAndBackpressure();continuous_policy_test::cooldownAndAbandonment();
        continuous_policy_test::lifecycleAndTokenOwnership();continuous_policy_test::malformedAndCapacity();
        std::cout<<"PASS native continuous impostor scheduler CPU "<<continuous_policy_test::checks<<" checks devices=0 GLContexts=0\n";
        return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL native continuous impostor scheduler: "<<error.what()<<'\n';return 1; }
}
