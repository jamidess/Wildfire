// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define FIREDODO_NATIVE_PROBE_UPDATE_TEST
#include "../firedodo_native_reflection_probe_viewer_scope.h"
#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace firedodo_native
{
// Same test-only artifact access as the update-policy regression. These are
// owned metadata controls, not a claim to construct a real native GPU cube.
class ReflectionProbeUpdateTestAccess
{
public:
    static ReflectionProbeNativeArtifact make(ReflectionProbeArtifactInfo info,
        std::shared_ptr<const void> owner=std::make_shared<int>(7))
    { return ReflectionProbeNativeArtifact(std::move(info),std::move(owner)); }
};
}

namespace
{
using namespace firedodo_native;
unsigned checks=0;
void need(bool condition,const char* message)
{
    if(!condition) throw std::runtime_error(message);
    ++checks;
}
ReflectionProbeViewerScope scope()
{
    ReflectionProbeViewerScope value;
    value.backend=11;value.queue=12;value.provider=13;
    value.backendEpoch=14;value.managerEpoch=15;value.defaultProbe=16;
    value.config={128,0,true};return value;
}
struct PublicationFixture
{
    ReflectionProbeViewerScope captured=scope();
    // Producer epoch/fence/queue identities are not interchangeable with
    // backend/manager epochs or the viewer's raw queue scheduling witness.
    ReflectionProbeUpdateIdentity identity{11,13,101,16,103,107};
    ReflectionProbeUpdatePolicy policy;
    Id resource=1000,fence=1;
    void ready(ReflectionProbeUpdateCheck value,const char* message)
    { need(value==ReflectionProbeUpdateCheck::Ready,message); }
    ReflectionProbeNativeArtifact artifact(ReflectionProbeArtifactKind kind,Id generation,
        unsigned face=0,ReflectionProbeSourcePhase phase=ReflectionProbeSourcePhase::Direct)
    {
        ReflectionProbeArtifactInfo info;
        info.identity=identity;info.generation=generation;info.resource=++resource;
        info.kind=kind;info.face=face;
        info.phase=kind==ReflectionProbeArtifactKind::Radiance?ReflectionProbeSourcePhase::Bounce:phase;
        info.extent=kind==ReflectionProbeArtifactKind::SourceHdrFace?captured.config.sourceExtent():
            kind==ReflectionProbeArtifactKind::Irradiance?Extent{16,16}:
                Extent{captured.config.resolution,captured.config.resolution};
        info.mipLevels=kind==ReflectionProbeArtifactKind::SourceHdrFace ||
            kind==ReflectionProbeArtifactKind::Irradiance?1:captured.config.radianceMipLevels();
        return ReflectionProbeUpdateTestAccess::make(info);
    }
    void init()
    {
        ready(policy.reset(identity,captured.config),"publication fixture production policy reset");
        ready(policy.advance(fence),"publication fixture authoritative bootstrap completion");
        ready(policy.installBootstrap(artifact(ReflectionProbeArtifactKind::ClearedRadiance,0),fence,fence),
            "publication fixture explicit completed native-clear metadata");
    }
    ReflectionProbeFaceObservation observation(unsigned index) const
    {
        ReflectionProbeFaceObservation value;
        value.frame=100+index;value.camera=200+index;value.face=index%6;
        value.phase=index<6?ReflectionProbeSourcePhase::Direct:ReflectionProbeSourcePhase::Bounce;
        value.extent=captured.config.sourceExtent();value.origin={float(index),0,10};
        value.view[0]=value.view[5]=value.view[10]=value.view[15]=1;
        value.nearClip=.1f;value.farClip=64;
        value.projection={1,0,0,0,0,1,0,0,0,0,-1.00312984f,-1,0,0,-.200312984f,0};
        value.profile=reflectionProbeSourceProfile(captured.config,value.phase);return value;
    }
    void faces(Id generation,unsigned begin,unsigned end)
    {
        for(unsigned index=begin;index<end;++index) {
            const auto observed=observation(index);
            ready(policy.acceptFace(observed,artifact(ReflectionProbeArtifactKind::SourceHdrFace,
                generation,observed.face,observed.phase),++fence),"publication fixture actual ordered source-face policy");
        }
    }
    void irradiance(Id generation)
    {
        ready(policy.attachIrradiance(artifact(ReflectionProbeArtifactKind::Irradiance,generation),++fence),
            "publication fixture complete direct cube and filter submission");
        ready(policy.advance(fence),"publication fixture irradiance filter completion");
    }
    void radiance(Id generation)
    {
        ready(policy.attachRadiance(artifact(ReflectionProbeArtifactKind::Radiance,generation),++fence),
            "publication fixture complete bounce cube and final filter submission");
    }
    void complete(Id generation)
    {
        ready(policy.begin(generation,1),"publication fixture begin generation");
        faces(generation,0,6);irradiance(generation);faces(generation,6,12);radiance(generation);
        ready(policy.publish(fence),"publication fixture final-fence publication");
    }
    bool selectable() const
    { return reflectionProbeViewerPublicationValid(captured,captured,identity,policy.published()); }
};
void identityAndConfiguration()
{
    const auto captured=scope();
    need(captured.valid() && captured.matches(captured),"complete observed scope matches itself");
    ReflectionProbeViewerScope missing;
    need(!missing.valid() && !missing.matches(missing),"two unobserved scopes never match");
    Id ReflectionProbeViewerScope::* const fields[]{
        &ReflectionProbeViewerScope::backend,&ReflectionProbeViewerScope::queue,
        &ReflectionProbeViewerScope::provider,&ReflectionProbeViewerScope::backendEpoch,
        &ReflectionProbeViewerScope::managerEpoch,&ReflectionProbeViewerScope::defaultProbe};
    for(auto field:fields)
    {
        auto current=captured;current.*field=0;
        need(!current.valid() && !captured.matches(current) && !current.matches(captured),"zero witness is unobserved");
        current=captured;current.*field=invalidCompletion;
        need(!current.valid() && !captured.matches(current),"completion sentinel is never an identity");
        current=captured;++(current.*field);
        need(current.valid() && !captured.matches(current) && !current.matches(captured),"changed live witness revokes pending scope");
    }
    auto current=captured;current.config.resolution=256;
    need(current.valid() && !captured.matches(current),"actual resolution drift invalidates scope");
    current=captured;current.config.probeLevel=1;
    need(current.valid() && !captured.matches(current),"actual linked probe level drift invalidates scope");
    current=captured;current.config.shadows=false;
    need(current.valid() && !captured.matches(current),"actual shadow profile drift invalidates scope");
    current=captured;current.hdr=false;
    need(current.valid() && !captured.matches(current) && current.matches(current),"radiance storage mode drift invalidates scope");
    for(unsigned resolution:{16u,32u,63u,96u,1024u,2048u})
    {
        current=captured;current.config.resolution=resolution;
        need(!current.valid() && !captured.matches(current),"unwitnessed production resolution rejected");
    }
    for(unsigned resolution:{64u,128u,256u,512u})
    {
        current=captured;current.config.resolution=resolution;
        need(current.valid() && current.matches(current),"supported witnessed resolution admitted");
    }
    current=captured;current.config.probeLevel=4;
    need(!current.valid(),"invalid compiled probe level rejected");
}
void safeRetirementAndRequests()
{
    need(reflectionProbeViewerSafeToRelease(false,false,0,false),"unsubmitted constructor failure releases safely");
    need(!reflectionProbeViewerSafeToRelease(false,true,0,false),"uncertain constructor submission is retained");
    need(!reflectionProbeViewerSafeToRelease(false,false,1,false),"submitted work is retained despite created=false");
    need(!reflectionProbeViewerSafeToRelease(true,false,0,false),"created owner still requires authoritative retirement");
    need(!reflectionProbeViewerSafeToRelease(true,false,4,false),"outstanding queue work is retained");
    need(!reflectionProbeViewerSafeToRelease(true,true,4,false),"poisoned outstanding work is retained");
    need(reflectionProbeViewerSafeToRelease(true,false,4,true),"actual terminal fence permits release");
    bool pending=reflectionProbeViewerRequestPending(false,true,false);
    need(pending,"fresh request remains pending while GPU busy");
    for(unsigned frame=0;frame<4096;++frame)
        pending=reflectionProbeViewerRequestPending(pending,false,false);
    need(pending,"elapsed frames do not consume or approve a request");
    pending=reflectionProbeViewerRequestPending(pending,false,true);
    need(!pending,"successful actual arm consumes pending request");
    need(!reflectionProbeViewerRequestPending(false,false,false),"idle frames do not invent requests");
    need(!reflectionProbeViewerRequestPending(false,true,true),"same-call real arm consumes fresh request");
    need(reflectionProbeViewerRequestPending(false,true,false),"later explicit request remains independent");
}
void publicationMetadataIndependence()
{
    // These are immutable scope witnesses, not invented GPU artifacts. The
    // actual native lease lifetime remains the producer/consumer's ownership.
    auto owner=std::make_shared<const ReflectionProbeViewerScope>(scope());
    auto completedMetadata=owner;
    auto replacement=scope();++replacement.managerEpoch;
    need(!owner->matches(replacement),"reset revokes pending admission");
    owner=std::make_shared<const ReflectionProbeViewerScope>(replacement);
    need(completedMetadata->managerEpoch==15 && owner->managerEpoch==16,
        "replacement scope cannot mutate old completed metadata");
    owner.reset();
    need(completedMetadata->valid() && completedMetadata->defaultProbe==16,
        "external completed metadata remains independently held");
}

void publicationSelectionLifecycle()
{
    PublicationFixture f;
    need(!f.selectable(),"uninitialized producer has no ordinary consumer publication");
    f.init();
    need(!f.selectable(),"completed clear bootstrap is not an ordinary filtered publication");
    f.ready(f.policy.begin(1,1),"first ordinary-consumer publication begins");
    need(!f.selectable(),"direct source feedback cannot authorize an ordinary consumer switch");
    f.faces(1,0,6);
    need(!f.selectable(),"six direct source faces are not a complete publication");
    f.irradiance(1);
    {
        const auto source=f.policy.source();
        need(source.ready && !f.selectable(),"fresh completed irradiance alone cannot switch ordinary consumers");
        auto feedback=std::make_shared<ReflectionProbePublishedGeneration>();
        feedback->identity=f.identity;feedback->config=f.captured.config;
        feedback->generation=1;feedback->completedFence=f.fence;
        feedback->radiance=source.radiance;feedback->irradiance=source.irradiance;
        need(!reflectionProbeViewerPublicationValid(f.captured,f.captured,f.identity,feedback),
            "source bootstrap-radiance and fresh-irradiance feedback cannot masquerade as one completed bank");
    }
    f.faces(1,6,12);f.radiance(1);
    need(!f.selectable(),"submitted final radiance is not published before authoritative completion");
    need(f.policy.publish(f.fence-1)==ReflectionProbeUpdateCheck::NotReady && !f.selectable(),
        "incomplete final fence cannot switch ordinary consumers");
    f.ready(f.policy.publish(f.fence),"completed first generation publishes");
    auto first=f.policy.published();
    need(f.selectable() && first->generation==1,
        "complete production-policy publication is selectable with matching live scope");
    need(f.captured.queue!=f.identity.queue && f.captured.backendEpoch!=f.identity.epoch &&
        f.captured.managerEpoch!=f.identity.epoch,
        "viewer scope witnesses remain distinct from producer COM queue and generation epoch domains");
    std::weak_ptr<const void> firstRadiance=first->radiance.owner(),firstIrradiance=first->irradiance.owner();
    auto existingConsumer=first;
    f.ready(f.policy.begin(2,1),"replacement generation starts with old completed bank visible");
    need(f.selectable() && f.policy.published()==first,
        "ordinary consumers retain generation one during replacement direct faces");
    f.faces(2,0,6);f.irradiance(2);
    {
        const auto source=f.policy.source();
        need(source.ready && source.radiance.info().generation==1 && source.irradiance.info().generation==2,
            "production bounce feedback intentionally combines different source generations");
        auto mixed=std::make_shared<ReflectionProbePublishedGeneration>(*first);
        mixed->irradiance=source.irradiance;
        need(!reflectionProbeViewerPublicationValid(f.captured,f.captured,f.identity,mixed),
            "mixed source feedback generations never replace an ordinary consumer bank");
    }
    need(f.selectable() && f.policy.published()==first,"fresh replacement irradiance leaves old publication selectable");
    f.faces(2,6,12);f.radiance(2);
    need(f.policy.publish(f.fence-1)==ReflectionProbeUpdateCheck::NotReady &&
        f.selectable() && f.policy.published()==first,
        "old completed publication remains selected until replacement final fence");
    f.ready(f.policy.publish(f.fence),"complete replacement publishes atomically");
    need(f.selectable() && f.policy.published()!=first && f.policy.published()->generation==2,
        "ordinary consumer selection switches to the complete replacement only");
    first.reset();
    need(!firstRadiance.expired() && !firstIrradiance.expired() && existingConsumer->generation==1,
        "already selected old consumer retains independent immutable artifact ownership");
    existingConsumer.reset();
    need(firstRadiance.expired() && firstIrradiance.expired(),
        "new publication does not recursively retain the released old consumer bank");

    PublicationFixture canceled;canceled.init();canceled.complete(1);
    const auto prior=canceled.policy.published();
    canceled.ready(canceled.policy.begin(2,1),"same-epoch update before cancellation");
    canceled.faces(2,0,6);canceled.irradiance(2);
    canceled.policy.cancelPending();
    need(canceled.policy.published()==prior && canceled.selectable(),
        "canceling same-epoch replacement two leaves generation one selectable");
    need(canceled.policy.begin(2,1)==ReflectionProbeUpdateCheck::StaleGeneration && canceled.selectable(),
        "stale canceled generation cannot alter the completed consumer bank");
}

void publicationScopeAndArtifactRejections()
{
    PublicationFixture f;f.init();f.complete(1);
    const auto publication=f.policy.published();
    need(f.selectable(),"publication rejection controls start from real completed policy sequence");
    need(!reflectionProbeViewerPublicationValid(f.captured,f.captured,f.identity,{}),"absent publication is not selectable");
    need(!reflectionProbeViewerPublicationValid({},f.captured,f.identity,publication) &&
        !reflectionProbeViewerPublicationValid(f.captured,{},f.identity,publication),
        "both captured and current scopes require observed ownership");
    Id ReflectionProbeViewerScope::* const scopeFields[]{
        &ReflectionProbeViewerScope::backend,&ReflectionProbeViewerScope::queue,&ReflectionProbeViewerScope::provider,
        &ReflectionProbeViewerScope::backendEpoch,&ReflectionProbeViewerScope::managerEpoch,&ReflectionProbeViewerScope::defaultProbe};
    for(auto field:scopeFields) {
        auto current=f.captured;++(current.*field);
        need(current.valid() && !reflectionProbeViewerPublicationValid(f.captured,current,f.identity,publication),
            "each changed live scope identity or epoch disables new consumer selection");
        current=f.captured;current.*field=0;
        need(!reflectionProbeViewerPublicationValid(f.captured,current,f.identity,publication),
            "missing live scope witness cannot select a retained publication");
        current=f.captured;current.*field=invalidCompletion;
        need(!reflectionProbeViewerPublicationValid(f.captured,current,f.identity,publication),
            "scope completion sentinel cannot authorize a consumer switch");
    }
    for(unsigned change=0;change<4;++change) {
        auto current=f.captured;
        if(change==0) current.config.resolution=256;
        else if(change==1) current.config.probeLevel=1;
        else if(change==2) current.config.shadows=false;
        else current.hdr=false;
        need(!reflectionProbeViewerPublicationValid(f.captured,current,f.identity,publication),
            "resolution linked level shadow profile and HDR changes each reject new ordinary selection");
    }
    Id ReflectionProbeUpdateIdentity::* const producerFields[]{
        &ReflectionProbeUpdateIdentity::backend,&ReflectionProbeUpdateIdentity::provider,
        &ReflectionProbeUpdateIdentity::epoch,&ReflectionProbeUpdateIdentity::defaultProbe,
        &ReflectionProbeUpdateIdentity::queue,&ReflectionProbeUpdateIdentity::fence};
    for(auto field:producerFields) {
        auto expected=f.identity;++(expected.*field);
        need(!reflectionProbeViewerPublicationValid(f.captured,f.captured,expected,publication),
            "each foreign expected producer identity rejects a completed witness");
        expected=f.identity;expected.*field=0;
        need(!reflectionProbeViewerPublicationValid(f.captured,f.captured,expected,publication),
            "incomplete expected producer identity cannot select a publication");
    }
    const auto reject=[&](auto mutate,const char* message) {
        auto changed=std::make_shared<ReflectionProbePublishedGeneration>(*publication);mutate(*changed);
        need(!reflectionProbeViewerPublicationValid(f.captured,f.captured,f.identity,changed),message);
    };
    reject([](auto& p){++p.identity.epoch;},"publication witness must belong to expected producer epoch");
    reject([](auto& p){p.config.resolution=256;},"publication resolution must match captured source configuration");
    reject([](auto& p){p.config.probeLevel=1;},"publication linked level must match captured source configuration");
    reject([](auto& p){p.config.shadows=false;},"publication shadow profile must match captured source configuration");
    reject([](auto& p){p.generation=0;},"zero publication generation rejected");
    reject([](auto& p){p.generation=invalidCompletion;},"sentinel publication generation rejected");
    reject([](auto& p){p.completedFence=0;},"publication requires an observed final completion");
    reject([](auto& p){p.completedFence=invalidCompletion;},"removed-device completion is not publication readiness");
    reject([](auto& p){p.radiance={};},"missing radiance artifact rejected");
    reject([](auto& p){p.irradiance={};},"missing irradiance artifact rejected");
    const auto rejectArtifact=[&](bool irradiance,auto mutate,const char* message) {
        auto changed=std::make_shared<ReflectionProbePublishedGeneration>(*publication);
        auto& artifact=irradiance?changed->irradiance:changed->radiance;
        auto info=artifact.info();mutate(info);
        artifact=ReflectionProbeUpdateTestAccess::make(info,artifact.owner());
        need(!reflectionProbeViewerPublicationValid(f.captured,f.captured,f.identity,changed),message);
    };
    for(bool irradiance:{false,true}) {
        for(auto field:producerFields)
            rejectArtifact(irradiance,[&](auto& info){++(info.identity.*field);},
                "each artifact identity must match the exact expected producer");
        rejectArtifact(irradiance,[](auto& info){++info.generation;},"both artifacts must share publication generation");
        rejectArtifact(irradiance,[](auto& info){info.generation=0;},"bootstrap generation cannot enter published consumer pair");
        rejectArtifact(irradiance,[](auto& info){info.kind=ReflectionProbeArtifactKind::SourceHdrFace;},
            "source face cannot masquerade as a filtered cube artifact");
        rejectArtifact(irradiance,[](auto& info){info.phase=info.phase==ReflectionProbeSourcePhase::Direct?
            ReflectionProbeSourcePhase::Bounce:ReflectionProbeSourcePhase::Direct;},"published cube phase is part of its role");
        rejectArtifact(irradiance,[](auto& info){info.face=1;},"cube artifact cannot designate one source face");
        rejectArtifact(irradiance,[](auto& info){++info.mipLevels;},"published cube mip topology remains exact");
        rejectArtifact(irradiance,[](auto& info){++info.extent.width;},"published cube width remains exact");
        rejectArtifact(irradiance,[](auto& info){++info.extent.height;},"published cube height remains exact");
        rejectArtifact(irradiance,[](auto& info){info.resource=0;},"unidentified artifact resource is not a native cube");
    }
    rejectArtifact(false,[](auto& info){info.kind=ReflectionProbeArtifactKind::ClearedRadiance;},
        "even an owned cleared cube cannot replace published radiance");
    rejectArtifact(true,[&](auto& info){info.resource=publication->radiance.info().resource;},
        "radiance and irradiance resource identities cannot alias");
    reject([&](auto& p){p.irradiance=ReflectionProbeUpdateTestAccess::make(p.irradiance.info(),p.radiance.owner());},
        "different resource labels cannot hide one shared artifact owner");
    reject([](auto& p){p.radiance=ReflectionProbeUpdateTestAccess::make(p.radiance.info(),{});},
        "unowned filtered metadata cannot select a consumer provider");
    reject([](auto& p){
        auto common=std::make_shared<std::array<int,2>>();
        p.radiance=ReflectionProbeUpdateTestAccess::make(p.radiance.info(),
            std::shared_ptr<const void>(common,&(*common)[0]));
        p.irradiance=ReflectionProbeUpdateTestAccess::make(p.irradiance.info(),
            std::shared_ptr<const void>(common,&(*common)[1]));
    },"different owner pointers sharing one control block cannot masquerade as independent native cubes");
    need(f.selectable() && publication->generation==1 && publication->radiance.owner() && publication->irradiance.owner(),
        "read-only rejection controls never revoke or mutate existing completed consumer ownership");
}
}
int main()
{
    try
    {
        identityAndConfiguration();safeRetirementAndRequests();publicationMetadataIndependence();
        publicationSelectionLifecycle();publicationScopeAndArtifactRejections();
        std::cout<<"[PASS] Native probe viewer scope: "<<checks
            <<" controls; actual identity/epoch/config admission, safe unsubmitted release,"
              " retained busy request, completed-generation consumer admission and independent metadata ownership.\n";
        return 0;
    }
    catch(const std::exception& error)
    { std::cerr<<"[FAIL] "<<error.what()<<'\n';return 1; }
}
