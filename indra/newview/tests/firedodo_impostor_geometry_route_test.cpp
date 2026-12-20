// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_impostor_geometry_route.h"
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace geometry_route_test
{
using namespace firedodo_native;
unsigned checks=0;
void check(bool value,const char* label) { ++checks;if(!value)throw std::runtime_error(label); }
ImpostorRegistryUuid uuid(unsigned tag) {
    ImpostorRegistryUuid result{};result[0]=static_cast<std::uint8_t>(tag);
    result[1]=static_cast<std::uint8_t>(tag>>8);result[15]=0x79;return result;
}
ImpostorGeometryRouteCandidate candidate(unsigned tag,bool ready=false) {
    ImpostorGeometryRouteCandidate result;result.uuid=uuid(tag);
    result.lifetimeCookie=0x1000+tag;result.cacheReady=ready;return result;
}
ImpostorGeometryRouteScope scope(Id frame=1,Id backend=71,std::uintptr_t owner=0x7180) {
    ImpostorGeometryRouteScope result;result.frame=frame;result.backend=backend;result.ownerCookie=owner;return result;
}
bool geometry(const NativeImpostorGeometryRoute& policy,const ImpostorGeometryRouteScope& current,
    const ImpostorGeometryRouteCandidate& c) { return policy.selected(current,c.uuid,c.lifetimeCookie); }
bool billboard(const NativeImpostorGeometryRoute& policy,const ImpostorGeometryRouteScope& current,
    const ImpostorGeometryRouteCandidate& c) { return policy.billboard(current,c.uuid,c.lifetimeCookie); }
void neither(const NativeImpostorGeometryRoute& policy,const ImpostorGeometryRouteScope& current,
    const ImpostorGeometryRouteCandidate& c,const char* label) {
    check(!geometry(policy,current,c)&&!billboard(policy,current,c),label);
}

void mixedScene()
{
    static_assert(!std::is_copy_constructible<NativeImpostorGeometryRoute>::value,"borrowed frame route cannot be duplicated");
    static_assert(!std::is_move_constructible<NativeImpostorGeometryRoute>::value,"frame owner address remains stable");
    NativeImpostorGeometryRoute policy;auto current=scope();
    std::array<ImpostorGeometryRouteCandidate,5> batch{candidate(1,true),candidate(2,true),candidate(3),candidate(4),candidate(5)};
    batch[1].sourceSupported=false; // A structural/material source restriction must not authorize reuse.
    batch[4].self=true;
    check(policy.valid()&&policy.size()==0&&policy.billboardSize()==0&&
        NativeImpostorGeometryRoute::maxGeometryAvatars==16,"main-scene ordinary geometry has an independent finite default bound");
    check(policy.arm(current,true,false,batch.data(),batch.size()),"complete mixed scene admits before culling");
    check(policy.status()==ImpostorGeometryRouteStatus::Ready&&policy.size()==3&&policy.billboardSize()==1,
        "ready supported source stays billboard while unsupported/cold/pending sources use geometry");
    check(billboard(policy,current,batch[0])&&!geometry(policy,current,batch[0]),"current ready native cache gets only a held billboard route");
    for(std::size_t at=1;at<4;++at)
        check(geometry(policy,current,batch[at])&&!billboard(policy,current,batch[at]),"each geometry avatar has no simultaneous billboard or cache hold");
    neither(policy,current,batch[4],"self avatar is excluded from OTHER promotion and cache hold");
    const auto& stats=policy.stats();
    check(stats.candidates==5&&stats.eligible==4&&stats.selected==3&&stats.billboards==1&&stats.excluded==1&&
        stats.sourceUnsupported==1&&stats.cacheMissing==2,"mixed scene reasons distinguish source whitelist from cold current native cache");
    // A stock dirty transition after selection is held only for the chosen
    // current cache through this scene; the caller retains that dirty flag.
    batch[0].cacheReady=false;
    check(billboard(policy,current,batch[0]),"changing next-source demand does not rewrite an already frozen current-frame billboard");
    auto next=current;++next.frame;
    check(!billboard(policy,next,batch[0]),"the billboard hold never delays ordinary regeneration in the next viewer frame");
    check(policy.arm(next,true,false,batch.data(),batch.size())&&geometry(policy,next,batch[0])&&!billboard(policy,next,batch[0]),
        "a dirty/missing cache observed before the next arm gets geometry and no regeneration hold");
}

void privacyAndExistingLimits()
{
    struct Mutation { bool ImpostorGeometryRouteCandidate::*field;bool value; };
    const std::array<Mutation,14> exclusions{{
        {&ImpostorGeometryRouteCandidate::naturalRankImpostor,false},
        {&ImpostorGeometryRouteCandidate::visible,false},{&ImpostorGeometryRouteCandidate::fullyLoaded,false},
        {&ImpostorGeometryRouteCandidate::built,false},{&ImpostorGeometryRouteCandidate::normalAppearance,false},
        {&ImpostorGeometryRouteCandidate::friendsAllowed,false},{&ImpostorGeometryRouteCandidate::self,true},
        {&ImpostorGeometryRouteCandidate::dummy,true},{&ImpostorGeometryRouteCandidate::ui,true},
        {&ImpostorGeometryRouteCandidate::control,true},{&ImpostorGeometryRouteCandidate::muted,true},
        {&ImpostorGeometryRouteCandidate::rlv,true},{&ImpostorGeometryRouteCandidate::tooComplex,true},
        {&ImpostorGeometryRouteCandidate::tooSlow,true}
    }};
    for(const auto& exclusion:exclusions)for(bool ready:{false,true}) {
        NativeImpostorGeometryRoute policy;auto current=scope();
        auto protectedAvatar=candidate(1,ready);protectedAvatar.*(exclusion.field)=exclusion.value;
        protectedAvatar.sourceSupported=false;protectedAvatar.geometrySupported=false;
        const std::array<ImpostorGeometryRouteCandidate,2> batch{protectedAvatar,candidate(2,true)};
        check(policy.arm(current,true,false,batch.data(),batch.size()),"excluded avatar cannot force or poison ordinary geometry selection");
        neither(policy,current,protectedAvatar,"muting/RLV/appearance/loading/friend/cost limits never receive geometry or a source hold");
        check(policy.size()==0&&policy.billboardSize()==1&&billboard(policy,current,batch[1]),
            "a protected avatar does not interfere with a different valid ready native image");
    }
}

void scopeAndIncarnation()
{
    NativeImpostorGeometryRoute policy;const auto current=scope();
    const std::array<ImpostorGeometryRouteCandidate,2> batch{candidate(1),candidate(2,true)};
    check(policy.arm(current,true,false,batch.data(),batch.size()),"identity scope setup");
    auto shadow=current;shadow.mainWorld=false;shadow.shadow=true;
    check(geometry(policy,shadow,batch[0])&&billboard(policy,shadow,batch[1]),"same owned sun-shadow phase uses the same geometry/billboard decision");
    auto outside=current;outside.mainWorld=false;
    for(const auto& c:batch)neither(policy,outside,c,"non-world non-shadow camera cannot use a scene route");
    const std::array<bool ImpostorGeometryRouteScope::*,4> forbidden{{
        &ImpostorGeometryRouteScope::impostorSource,&ImpostorGeometryRouteScope::reflection,
        &ImpostorGeometryRouteScope::cube,&ImpostorGeometryRouteScope::hud}};
    for(auto field:forbidden) {
        auto phase=current;phase.*field=true;
        for(const auto& c:batch)neither(policy,phase,c,"source/reflection/cube/HUD phase retains ordinary classification and regeneration");
        phase.shadow=true;
        for(const auto& c:batch)neither(policy,phase,c,"a forbidden phase cannot gain access by also claiming a shadow phase");
    }
    std::array<ImpostorGeometryRouteScope,7> foreign{current,current,current,current,current,current,current};
    foreign[0].frame=0;foreign[1].frame=invalidCompletion;foreign[2].frame=2;
    foreign[3].backend=0;foreign[4].backend=72;foreign[5].ownerCookie=0;foreign[6].ownerCookie=0x7181;
    for(const auto& query:foreign)for(const auto& c:batch)
        neither(policy,query,c,"exact frame/backend/owner is mandatory even for a cached-ready avatar");
    for(const auto& original:batch) {
        auto c=original;++c.lifetimeCookie;
        neither(policy,current,c,"recreated object at same UUID cannot inherit an old frame route");
        c=original;c.uuid=uuid(99);neither(policy,current,c,"foreign full UUID cannot alias a frame route");
        c=original;c.lifetimeCookie=0;neither(policy,current,c,"null observed lifetime cannot select either path");
    }
}

void atomicRefusals()
{
    NativeImpostorGeometryRoute policy(2);auto current=scope();
    std::array<ImpostorGeometryRouteCandidate,4> batch{candidate(1,true),candidate(2),candidate(3),candidate(4)};
    check(!policy.arm(current,true,false,batch.data(),batch.size())&&policy.status()==ImpostorGeometryRouteStatus::CapacityExceeded&&
        policy.stats().capacity==1,"too many cold sources refuse the whole finite geometry batch");
    for(const auto& c:batch)neither(policy,current,c,"over-capacity refusal cannot leave a partial promotion or cache hold");
    check(policy.size()==0&&policy.billboardSize()==0,"refused selection never commits staged entries");
    ++current.frame;batch[3].cacheReady=true;
    check(policy.arm(current,true,false,batch.data(),batch.size())&&policy.size()==2&&policy.billboardSize()==2,
        "billboard images do not consume the ordinary-geometry avatar budget");
    ++current.frame;batch[1].geometrySupported=false;
    check(!policy.arm(current,true,false,batch.data(),batch.size())&&policy.status()==ImpostorGeometryRouteStatus::GeometryUnsupported,
        "unknown ordinary geometry family refuses the scene instead of promoting only the body");
    for(const auto& c:batch)neither(policy,current,c,"geometry-family refusal revokes ready billboard holds as well as geometry");
    ++current.frame;batch[1].cacheReady=true;
    check(policy.arm(current,true,false,batch.data(),batch.size())&&billboard(policy,current,batch[1]),
        "an admitted ready native image needs no speculative permission to render its original geometry family");
    ++current.frame;batch[1].sourceSupported=false;
    check(!policy.arm(current,true,false,batch.data(),batch.size())&&policy.status()==ImpostorGeometryRouteStatus::GeometryUnsupported,
        "a ready image does not override a source admission restriction when ordinary geometry is unsupported too");
}

void malformedBatchAndOwner()
{
    NativeImpostorGeometryRoute policy;auto current=scope();
    std::array<ImpostorGeometryRouteCandidate,2> batch{candidate(1),candidate(2,true)};
    check(policy.arm(current,true,false,batch.data(),batch.size()),"malformed batch initial valid route");
    ++current.frame;batch[1].uuid=batch[0].uuid;
    check(!policy.arm(current,true,false,batch.data(),batch.size())&&policy.status()==ImpostorGeometryRouteStatus::DuplicateCandidate,
        "two lifetimes observed for the same complete UUID cannot select authority by traversal order");
    for(const auto& c:batch)neither(policy,current,c,"duplicate refusal invalidates both route families");
    ++current.frame;batch[1].lifetimeCookie=batch[0].lifetimeCookie;
    check(!policy.arm(current,true,false,batch.data(),batch.size())&&policy.stats().duplicates==1,
        "repeated identical UUID/lifetime observations are not silently deduplicated");
    ++current.frame;batch={candidate(1),candidate(2,true)};batch[1].uuid={};
    check(!policy.arm(current,true,false,batch.data(),batch.size())&&policy.status()==ImpostorGeometryRouteStatus::InvalidCandidate,
        "null UUID cannot authorize a regular geometry candidate");
    ++current.frame;batch[1]=candidate(2);batch[1].lifetimeCookie=0;
    check(!policy.arm(current,true,false,batch.data(),batch.size()),"null lifetime poisons the batch before any route commits");
    ++current.frame;
    check(!policy.arm(current,true,false,nullptr,1)&&policy.stats().invalid==1,"nonempty input needs an owned bounded observation array");
    ++current.frame;
    check(!policy.arm(current,true,false,batch.data(),NativeImpostorGeometryRoute::maxCandidates+1),
        "oversized observation census rejects before reading beyond the supplied bounded array");
    ++current.frame;
    check(policy.arm(current,true,false,nullptr,0)&&policy.size()==0&&policy.billboardSize()==0,
        "an empty ordinary scene is valid without manufacturing avatar work");
    ++current.frame;batch={candidate(1),candidate(2,true)};
    check(!policy.arm(current,true,true,batch.data(),batch.size())&&policy.status()==ImpostorGeometryRouteStatus::DiagnosticOwned,
        "explicit self/depth/regression ownership excludes the ordinary route overlay");
    ++current.frame;
    check(policy.arm(current,true,false,batch.data(),batch.size()),"next unowned frame admits both route families");
    check(!policy.arm(current,false,false,batch.data(),batch.size())&&policy.status()==ImpostorGeometryRouteStatus::Inactive,
        "ending the ordinary request revokes the frame overlay");
    for(const auto& c:batch)neither(policy,current,c,"request removal revokes geometry and source hold immediately");
    check(!policy.arm(current,true,false,batch.data(),batch.size())&&policy.status()==ImpostorGeometryRouteStatus::StaleFrame,
        "same-frame rearm cannot turn a dismissed route into new permission");
    ++current.frame;auto shadow=current;shadow.mainWorld=false;shadow.shadow=true;
    check(!policy.arm(shadow,true,false,batch.data(),batch.size())&&policy.status()==ImpostorGeometryRouteStatus::InvalidScope,
        "a shadow observer cannot initiate a new world-scene classification overlay");
    ++current.frame;auto badBackend=current;badBackend.backend=0;
    check(!policy.arm(badBackend,true,false,batch.data(),batch.size()),"an explicit native backend must exist before promotion");
    check(!policy.arm(current,true,false,batch.data(),batch.size())&&policy.status()==ImpostorGeometryRouteStatus::StaleFrame,
        "repaired input cannot rewrite authority within an already refused frame");
}

void departuresAndNextFrames()
{
    NativeImpostorGeometryRoute policy;auto current=scope(100);
    std::array<ImpostorGeometryRouteCandidate,2> batch{candidate(1),candidate(2,true)};
    check(policy.arm(current,true,false,batch.data(),batch.size()),"departure setup");
    check(!policy.forget(batch[0].uuid,batch[0].lifetimeCookie+1)&&geometry(policy,current,batch[0]),
        "late destruction of another incarnation cannot revoke the current observed one");
    check(policy.forget(batch[0].uuid,batch[0].lifetimeCookie)&&!geometry(policy,current,batch[0])&&billboard(policy,current,batch[1]),
        "departing geometry avatar revokes only its own promotion");
    check(policy.forget(batch[1].uuid,batch[1].lifetimeCookie)&&policy.billboardSize()==0&&!billboard(policy,current,batch[1]),
        "departing cached avatar no longer holds ordinary regeneration");
    check(!policy.forget(batch[1].uuid,batch[1].lifetimeCookie),"duplicate departure notification is harmless");
    policy.reset();
    check(!policy.arm(current,true,false,batch.data(),batch.size()),"reset preserves consumed frame authority");
    ++current.frame;++batch[0].lifetimeCookie;++batch[1].lifetimeCookie;
    check(policy.arm(current,true,false,batch.data(),batch.size()),"new incarnation is selected only by a new complete-frame observation");
    auto old=batch[0];--old.lifetimeCookie;neither(policy,current,old,"old UUID incarnation stays revoked after recreation");
    auto next=current;++next.frame;++next.backend;
    check(policy.arm(next,true,false,batch.data(),batch.size())&&geometry(policy,next,batch[0])&&billboard(policy,next,batch[1]),
        "new backend takes only freshly owned geometry/billboard observations");
    for(const auto& c:batch)neither(policy,current,c,"old backend/frame cannot reuse a new request's choices");
    policy.reset();
    for(const auto& c:batch)neither(policy,next,c,"scope destruction restores both ordinary geometry classification and source scheduling");
}

void boundedCrowdsAndOrder()
{
    auto current=scope();NativeImpostorGeometryRoute policy;
    std::vector<ImpostorGeometryRouteCandidate> crowd;
    for(unsigned at=0;at<16;++at)crowd.push_back(candidate(at+1));
    check(policy.arm(current,true,false,crowd.data(),crowd.size())&&policy.size()==16,"all sixteen bounded geometry avatars can be admitted");
    ++current.frame;crowd.push_back(candidate(17));
    check(!policy.arm(current,true,false,crowd.data(),crowd.size())&&policy.stats().capacity==1&&policy.size()==0,
        "seventeenth geometry avatar refuses atomically rather than leaving one invisible");
    ++current.frame;crowd.back().cacheReady=true;
    check(policy.arm(current,true,false,crowd.data(),crowd.size())&&policy.size()==16&&policy.billboardSize()==1,
        "a mixed sixteen-geometry scene can still retain a ready native billboard");
    ++current.frame;crowd.clear();
    for(unsigned at=0;at<256;++at)crowd.push_back(candidate(at+1,true));
    check(policy.arm(current,true,false,crowd.data(),crowd.size())&&policy.billboardSize()==256&&policy.size()==0,
        "ready billboard identities retain the independent registry-sized bound");
    ++current.frame;crowd.push_back(candidate(257,true));
    check(!policy.arm(current,true,false,crowd.data(),crowd.size())&&policy.size()==0&&policy.billboardSize()==0,
        "ready-image hold overflow also refuses atomically instead of refreshing only an accidental subset");
    ++current.frame;crowd.clear();
    for(unsigned at=0;at<NativeImpostorGeometryRoute::maxCandidates;++at) {
        auto c=candidate(at+1);c.naturalRankImpostor=false;crowd.push_back(c);
    }
    check(policy.arm(current,true,false,crowd.data(),crowd.size())&&policy.stats().excluded==crowd.size()&&policy.size()==0,
        "large bounded ordinary-geometry roster consumes no promotion or source-hold slots");
    for(std::size_t limit:{std::size_t(0),std::size_t(17)}) {
        NativeImpostorGeometryRoute invalid(limit);auto c=candidate(1);
        check(!invalid.valid()&&!invalid.arm(scope(),true,false,&c,1)&&invalid.status()==ImpostorGeometryRouteStatus::InvalidConfig,
            "malformed budget cannot turn bounded ordinary geometry into an unlimited render request");
    }
    const std::array<ImpostorGeometryRouteCandidate,3> original{candidate(1),candidate(2,true),candidate(3)};
    auto reversed=original;std::reverse(reversed.begin(),reversed.end());
    NativeImpostorGeometryRoute left,right;auto a=scope(),b=scope(1,71,0x7190);
    check(left.arm(a,true,false,original.data(),original.size())&&right.arm(b,true,false,reversed.data(),reversed.size()),
        "each independent frame owner accepts a complete reordered batch");
    for(const auto& c:original) {
        check(geometry(left,a,c)==geometry(right,b,c)&&billboard(left,a,c)==billboard(right,b,c),
            "traversal order cannot decide which individual avatars receive geometry or cache holds");
        neither(left,b,c,"another frame owner's query cannot borrow this policy's selection");
        neither(right,a,c,"owner rejection applies symmetrically to both route families");
    }
}
}

int main()
{
    try {
        geometry_route_test::mixedScene();geometry_route_test::privacyAndExistingLimits();
        geometry_route_test::scopeAndIncarnation();geometry_route_test::atomicRefusals();
        geometry_route_test::malformedBatchAndOwner();geometry_route_test::departuresAndNextFrames();
        geometry_route_test::boundedCrowdsAndOrder();
        std::cout<<"PASS native impostor ordinary geometry route CPU "<<geometry_route_test::checks
            <<" checks devices=0 GLContexts=0 savedSettingsChanges=0\n";
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL native impostor ordinary geometry route: "<<error.what()<<'\n';return 1;
    }
}
