// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define FIREDODO_NATIVE_PROBE_UPDATE_TEST
#include "../firedodo_native_reflection_probe_update.h"
#include <iostream>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace firedodo_native
{
class ReflectionProbeUpdateTestAccess
{
public:
    static ReflectionProbeNativeArtifact make(ReflectionProbeArtifactInfo info,
        std::shared_ptr<const void> owner=std::make_shared<int>(7))
    {
        return ReflectionProbeNativeArtifact(info,std::move(owner));
    }
};
}

namespace
{
using namespace firedodo_native;
using Check=ReflectionProbeUpdateCheck;
using Stage=ReflectionProbeUpdateStage;
using Kind=ReflectionProbeArtifactKind;
using Phase=ReflectionProbeSourcePhase;
unsigned checks=0;
void need(bool value,const char* message)
{
    if(!value) throw std::runtime_error(message);
    ++checks;
}
void ready(Check check,const char* message) { need(check==Check::Ready,message); }

struct Fixture
{
    ReflectionProbeUpdateIdentity identity{11,12,13,14,15,16};
    ReflectionProbeUpdateConfig config{64,0,true};
    ReflectionProbeUpdatePolicy policy;
    Id nextResource=100,fence=1;
    std::weak_ptr<const void> bootstrapOwner;

    ReflectionProbeNativeArtifact artifact(Kind kind,Id generation,unsigned face=0,
        Phase phase=Phase::Direct,Id resource=0)
    {
        ReflectionProbeArtifactInfo info;
        info.identity=identity; info.generation=generation;
        info.resource=resource ? resource : ++nextResource;
        info.kind=kind; info.face=face; info.phase=phase;
        info.extent=kind==Kind::SourceHdrFace ? config.sourceExtent() :
            (kind==Kind::Irradiance ? Extent{16,16} : Extent{config.resolution,config.resolution});
        info.mipLevels=kind==Kind::SourceHdrFace || kind==Kind::Irradiance ? 1 : config.radianceMipLevels();
        return ReflectionProbeUpdateTestAccess::make(info);
    }

    ReflectionProbeFaceObservation observation(unsigned index) const
    {
        ReflectionProbeFaceObservation result;
        result.frame=1000+index; result.camera=500+index;
        result.phase=index<6 ? Phase::Direct : Phase::Bounce; result.face=index%6;
        result.extent=config.sourceExtent();
        result.origin={float(index),float(index*2),64.f+float(index)};
        result.view[0]=result.view[5]=result.view[10]=result.view[15]=1;
        result.view[12]=-result.origin[0]; result.view[13]=-result.origin[1];
        result.view[14]=-result.origin[2];
        result.nearClip=.1f; result.farClip=512.f;
        result.projection[0]=result.projection[5]=1;
        result.projection[10]=-1.0004f; result.projection[11]=-1;
        result.projection[14]=-.20004f;
        result.profile=reflectionProbeSourceProfile(config,result.phase);
        return result;
    }

    void init()
    {
        ready(policy.reset(identity,config),"valid reset");
        need(policy.begin(1,1)==Check::NotReady,"cannot seed from an absent/GL bank");
        auto clear=artifact(Kind::ClearedRadiance,0);
        bootstrapOwner=clear.owner();
        ready(policy.advance(fence),"observed clear completion");
        ready(policy.installBootstrap(clear,fence,fence),"explicit retired native clear bootstrap");
    }

    void face(unsigned index,Id generation,std::weak_ptr<const void>* owner=nullptr)
    {
        auto observed=observation(index);
        auto image=artifact(Kind::SourceHdrFace,generation,index%6,observed.phase);
        if(owner) *owner=image.owner();
        ready(policy.canAcceptFace(observed),"pure face preflight");
        ready(policy.acceptFace(observed,image,++fence),"ordered source face");
    }

    void complete(Id generation)
    {
        ready(policy.begin(generation,1),"begin complete cycle");
        for(unsigned index=0;index<6;++index) face(index,generation);
        ready(policy.attachIrradiance(artifact(Kind::Irradiance,generation),++fence),"complete cycle irradiance");
        ready(policy.advance(fence),"complete cycle irradiance retirement");
        for(unsigned index=6;index<12;++index) face(index,generation);
        ready(policy.attachRadiance(artifact(Kind::Radiance,generation),++fence),"complete cycle radiance");
        ready(policy.publish(fence),"complete cycle publication");
    }
};

void configurationAndProfiles()
{
    static_assert(!std::is_constructible<ReflectionProbeNativeArtifact,ReflectionProbeArtifactInfo,
        std::shared_ptr<const void>>::value,"only the native producer can wrap artifacts");
    ReflectionProbeUpdatePolicy empty;
    need(empty.advance(0)==Check::InvalidIdentity,"uninitialized retirement rejected");
    need(empty.begin(1,1)==Check::InvalidIdentity,"uninitialized begin rejected");
    Fixture fixture;
    auto invalid=fixture.identity; invalid.defaultProbe=0;
    need(empty.reset(invalid,fixture.config)==Check::InvalidIdentity,"only identified default probe");
    for(unsigned resolution:{0u,16u,32u,63u,65u,1024u,2048u})
    {
        auto config=fixture.config; config.resolution=resolution;
        need(empty.reset(fixture.identity,config)==Check::InvalidConfig,"stock resolution limits");
    }
    for(unsigned resolution:{64u,128u,256u,512u})
    {
        auto config=fixture.config; config.resolution=resolution;
        ready(empty.reset(fixture.identity,config),"stock power-of-two resolution");
        need((resolution>>(config.radianceMipLevels()-1))==2,"mip chain ends at2");
        need(config.sourceExtent().width==4*resolution,"actual standard sourceextent4R");
    }
    auto profile=reflectionProbeSourceProfile(fixture.config,Phase::Direct);
    need(profile.renderMask==reflectionProbeDefaultRenderMask,"exact six-category default mask");
    need(!profile.cloudsAllowed && !profile.starsAllowed && !profile.ssao,"direct excludes cloud/star/AO");
    need(profile.atmosphericsSkipped && profile.waterHazeSkipped && !profile.localLightsAllowed,
        "level0 post/lighting behavior");
    need(profile.hdrBeforeFinalize && profile.sunShadowCascades==2,"HDRsource and two probe cascades");
    profile=reflectionProbeSourceProfile(fixture.config,Phase::Bounce);
    need(profile.cloudsAllowed && !profile.starsAllowed,"only bounce allows clouds");
    auto detailed=fixture.config; detailed.probeLevel=1; detailed.shadows=false;
    profile=reflectionProbeSourceProfile(detailed,Phase::Direct);
    need(!profile.atmosphericsSkipped && !profile.waterHazeSkipped && profile.localLightsAllowed &&
        profile.sunShadowCascades==0,"detailed probe source profile");
    need(detailed.sourceDomain==ReflectionProbeSourceDomain::DefaultEnvironment && detailed.valid(),
        "existing config initialization retains default environment domain");
    auto boundedConfig=detailed;
    boundedConfig.sourceDomain=ReflectionProbeSourceDomain::BoundedPbrGeometry;
    need(boundedConfig.valid() && !(boundedConfig==detailed),"bounded PBR source is a distinct valid config");
    for(auto phase:{Phase::Direct,Phase::Bounce})
    {
        const auto boundedProfile=reflectionProbeSourceProfile(boundedConfig,phase);
        need(boundedProfile.renderMask==ProbePbrOpaque && !boundedProfile.cloudsAllowed &&
            !boundedProfile.starsAllowed && !boundedProfile.ssao &&
            !boundedProfile.localLightsAllowed && boundedProfile.atmosphericsSkipped &&
            boundedProfile.waterHazeSkipped && boundedProfile.hdrBeforeFinalize &&
            boundedProfile.sunShadowCascades==0,"bounded PBR declares its exact geometry-only source domain");
    }
    auto invalidDomain=boundedConfig; invalidDomain.probeLevel=0;
    need(!invalidDomain.valid(),"bounded PBR cannot replace default-only level zero");
    invalidDomain=boundedConfig; invalidDomain.shadows=true;
    need(!invalidDomain.valid(),"bounded PBR cannot claim unsupported shadow rendering");
    invalidDomain=boundedConfig; invalidDomain.sourceDomain=static_cast<ReflectionProbeSourceDomain>(99);
    need(!invalidDomain.valid(),"unknown source domain rejects");
    Fixture bounded; bounded.config=boundedConfig; bounded.init();
    ready(bounded.policy.begin(1,1),"bounded PBR generation starts under its explicit domain");
    auto boundedObservation=bounded.observation(0);
    ready(bounded.policy.canAcceptFace(boundedObservation),"bounded geometry profile admits its source face");
    boundedObservation.profile=reflectionProbeSourceProfile(detailed,Phase::Direct);
    need(bounded.policy.canAcceptFace(boundedObservation)==Check::InvalidObservation,
        "default environment mask cannot impersonate bounded PBR source geometry");
    Fixture bootstrap;
    ready(bootstrap.policy.reset(bootstrap.identity,bootstrap.config),"bootstrap rejection fixture");
    need(bootstrap.policy.installBootstrap(bootstrap.artifact(Kind::Radiance,0),1,1)==Check::InvalidArtifact,
        "ordinary radiance cannot masquerade as explicit native clear bootstrap");
    auto clear=bootstrap.artifact(Kind::ClearedRadiance,0);
    need(bootstrap.policy.installBootstrap(ReflectionProbeUpdateTestAccess::make(clear.info(),{}),1,1)==
        Check::InvalidArtifact,"unowned native clear rejected");
    need(bootstrap.policy.installBootstrap(clear,2,1)==Check::InvalidFence,"clear must finish before bootstrap");
    need(bootstrap.policy.installBootstrap(clear,1,invalidCompletion)==Check::InvalidFence,
        "device-removed clear completion rejected");
    need(bootstrap.policy.begin(1,1)==Check::NotReady,"failed bootstrap leaves generation unseeded");
}

void admissionAndPublication()
{
    Fixture f; f.init();
    need(f.policy.installBootstrap(f.artifact(Kind::Radiance,0),1,1)==Check::WrongStage,
        "bootstrap cannot be replaced opportunistically");
    need(f.policy.begin(0,1)==Check::StaleGeneration,"zero generation rejected");
    need(f.policy.begin(invalidCompletion,1)==Check::StaleGeneration,"sentinel generation rejected");
    need(f.policy.begin(1,std::numeric_limits<float>::infinity())==Check::InvalidObservation,
        "infinite fade rejected");
    need(f.policy.begin(1,-.1f)==Check::InvalidObservation,"negative fade rejected");
    need(f.policy.begin(1,1.1f)==Check::InvalidObservation,"oversized fade rejected");
    ready(f.policy.begin(1,.4f),"first generation begins");
    need(f.policy.source().ready && f.policy.source().irradianceScale==0 &&
        std::abs(f.policy.source().radianceScale-.2f)<.00001f,"direct uses prior native radiance half scale");
    const Id prior=f.policy.source().radiance.info().resource;
    need(!f.policy.source().irradiance.valid(),"bootstrap has no invented irradiance");
    need(f.policy.publish(f.fence)==Check::WrongStage,"cannot publish before sourcefaces");
    need(f.policy.begin(2,1)==Check::WrongStage,"one pending generation only");
    auto observed=f.observation(0);
    auto wrong=observed; wrong.face=1;
    need(f.policy.canAcceptFace(wrong)==Check::WrongFace,"out-of-order face preflight");
    for(unsigned failure=0;failure<11;++failure)
    {
        wrong=observed;
        switch(failure)
        {
        case 0: wrong.frame=0; break;
        case 1: wrong.camera=0; break;
        case 2: wrong.extent.width/=2; break;
        case 3: wrong.nearClip=0; break;
        case 4: wrong.origin[0]=std::numeric_limits<float>::quiet_NaN(); break;
        case 5: wrong.view={}; break;
        case 6: wrong.projection[0]=std::numeric_limits<float>::infinity(); break;
        case 7: wrong.profile.cloudsAllowed=true; break;
        case 8: wrong.profile.starsAllowed=true; break;
        case 9: wrong.profile.renderMask|=1u<<15; break;
        case 10: wrong.profile.sunShadowCascades=4; break;
        }
        need(f.policy.canAcceptFace(wrong)==Check::InvalidObservation,"invalid observed source rejected");
        need(f.policy.faceCount()==0,"preflight is read only");
    }
    auto source=f.artifact(Kind::SourceHdrFace,1);
    auto info=source.info(); info.identity.provider++;
    need(f.policy.acceptFace(observed,ReflectionProbeUpdateTestAccess::make(info),2)==Check::InvalidArtifact,
        "foreign provider input rejected");
    info=source.info(); info.generation=2;
    need(f.policy.acceptFace(observed,ReflectionProbeUpdateTestAccess::make(info),2)==Check::InvalidArtifact,
        "foreign generation input rejected");
    need(f.policy.acceptFace(observed,f.artifact(Kind::SourceHdrFace,1,0,Phase::Direct,prior),2)==
        Check::AliasedResource,"cannot overwrite prior source radiance");
    need(f.policy.acceptFace(observed,source,1)==Check::InvalidFence,"retired submission fence rejected");
    need(f.policy.attachIrradiance(f.artifact(Kind::Irradiance,1),2)==Check::WrongStage,
        "cannot filter irradiance from partial cube");
    std::array<std::weak_ptr<const void>,12> faceOwners;
    for(unsigned index=0;index<6;++index) f.face(index,1,&faceOwners[index]);
    need(f.policy.stage()==Stage::AwaitIrradiance && f.policy.faceCount()==6,"six direct faces boundary");
    need(!f.policy.source().ready && !f.policy.published(),"no partial bank advertised");
    need(f.policy.canAcceptFace(f.observation(6))==Check::WrongStage,"bounce waits fresh irradiance");
    auto irradiance=f.artifact(Kind::Irradiance,1);
    info=irradiance.info(); info.extent={64,64};
    need(f.policy.attachIrradiance(ReflectionProbeUpdateTestAccess::make(info),f.fence+1)==Check::InvalidArtifact,
        "actual irradiance extent16 enforced");
    ready(f.policy.attachIrradiance(irradiance,++f.fence),"attach fresh irradiance");
    need(f.policy.advance(f.fence-1)==Check::NotReady,"in-flight irradiance cannot feed bounce");
    need(f.policy.stage()==Stage::AwaitIrradianceFence && !f.policy.source().ready,"fencegate remains closed");
    ready(f.policy.advance(f.fence),"retired irradiance admits bounce");
    need(f.policy.source().radiance.info().resource==prior &&
        f.policy.source().irradiance.info().resource==irradiance.info().resource &&
        std::abs(f.policy.source().radianceScale-.4f)<.00001f &&
        std::abs(f.policy.source().irradianceScale-.4f)<.00001f,"bounce combines fresh irradiance and old radiance");
    need(f.policy.advance(f.fence-1)==Check::InvalidFence,"completion timeline cannot regress");
    for(unsigned index=6;index<12;++index) f.face(index,1,&faceOwners[index]);
    auto radiance=f.artifact(Kind::Radiance,1);
    info=radiance.info(); ++info.mipLevels;
    need(f.policy.attachRadiance(ReflectionProbeUpdateTestAccess::make(info),f.fence+1)==Check::InvalidArtifact,
        "unexpected1x1 output mip rejected");
    info=radiance.info(); info.resource=irradiance.info().resource;
    need(f.policy.attachRadiance(ReflectionProbeUpdateTestAccess::make(info),f.fence+1)==Check::AliasedResource,
        "radiance may not alias fresh irradiance");
    ready(f.policy.attachRadiance(radiance,++f.fence),"attach complete radiance");
    need(f.policy.publish(f.fence-1)==Check::NotReady && !f.policy.published(),"final fence prevents early publication");
    need(f.policy.publish(invalidCompletion)==Check::InvalidFence,"removed-device sentinel is not completion");
    ready(f.policy.publish(f.fence),"authoritative final completion publishes");
    const auto published=f.policy.published();
    need(published && published->generation==1 && published->completedFence==f.fence,"complete generation identity");
    need(published->faces[0].observation.origin[0]==0 && published->faces[11].observation.origin[0]==11 &&
        published->faces[0].observation.camera!=published->faces[11].observation.camera,
        "per-face moving source cameras preserved");
    observed.origin[0]=999;
    need(published->faces[0].observation.origin[0]==0,"observations are copied immutably");
    for(const auto& owner:faceOwners) need(owner.expired(),"sourceHDR lease retired after final completion");
    need(f.bootstrapOwner.expired(),"native clear bootstrap retired after first full generation");
    need(f.policy.stage()==Stage::Idle && !f.policy.generation() && !f.policy.source().ready,
        "no recursive pending ownership after publication");
    need(f.policy.begin(1,1)==Check::StaleGeneration,"published generation cannot replay");
}

void replacementResetAndLifetime()
{
    Fixture f; f.init(); f.complete(1);
    auto old=f.policy.published();
    std::weak_ptr<const void> oldRadiance=old->radiance.owner();
    const Id oldResource=old->radiance.info().resource;
    ready(f.policy.begin(2,1),"begin replacement");
    need(f.policy.published()==old && f.policy.source().radiance.info().resource==oldResource,
        "old completed generation remains visible during update");
    for(unsigned index=0;index<6;++index) f.face(index,2);
    ready(f.policy.attachIrradiance(f.artifact(Kind::Irradiance,2),++f.fence),"replacement fresh irradiance");
    ready(f.policy.advance(f.fence),"replacement irradiance completion");
    for(unsigned index=6;index<12;++index) f.face(index,2);
    ready(f.policy.attachRadiance(f.artifact(Kind::Radiance,2),++f.fence),"replacement radiance");
    need(f.policy.publish(f.fence-1)==Check::NotReady && f.policy.published()==old,
        "old bank survives incomplete replacement");
    ready(f.policy.publish(f.fence),"replacement publication");
    need(!oldRadiance.expired() && old->generation==1,"external immutable consumer can retain old output");
    old.reset();
    need(oldRadiance.expired(),"new generation does not retain recursive history");
    auto current=f.policy.published();
    ready(f.policy.begin(3,1),"pending generation before reset");
    f.face(0,3);
    ready(f.policy.reset(f.identity,f.config),"same-identity logical reset");
    need(f.policy.published()==current && f.policy.stage()==Stage::Idle,"compatible reset keeps completed bank");
    need(f.policy.begin(3,1)==Check::StaleGeneration,"canceled generation consumed");
    ready(f.policy.begin(4,0),"zero fade is valid");
    need(f.policy.source().radianceScale==0,"reset fade applies to prior radiance");
    f.policy.cancelPending();
    need(f.policy.begin(4,1)==Check::StaleGeneration,"explicit cancellation rejects late reuse");
    const Id completion=f.policy.completedFence();
    auto changed=f.identity; ++changed.epoch;
    ready(f.policy.reset(changed,f.config),"epoch reset");
    need(!f.policy.published() && f.policy.begin(1,1)==Check::NotReady,"new epoch needs native bootstrap");
    need(f.policy.completedFence()==completion,"same authoritative timeline persists over epoch reset");
    need(current->generation==2,"external old-epoch lease remains immutable");
    changed.queue=99; changed.fence=100;
    ready(f.policy.reset(changed,f.config),"new queue/fence identity");
    need(f.policy.completedFence()==0 && f.policy.lastSubmittedFence()==0,"new timeline starts independently");
}
}

int main()
{
    try
    {
        configurationAndProfiles(); admissionAndPublication(); replacementResetAndLifetime();
        std::cout<<"[PASS] Native default reflection-probe update: "<<checks
            <<" controls; ordered12faces, native bootstrap, source-eye ownership, irradiance/final fence gates,"
              " immutable replacement, no recursive GPU history; policy only, no live scene parity claim\n";
    }
    catch(const std::exception& error)
    {
        std::cerr<<"[FAIL] Native default reflection-probe update: "<<error.what()<<'\n'; return 1;
    }
}
