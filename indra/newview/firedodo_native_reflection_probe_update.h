// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native probe lifecycle with explicit source domains. This portable policy owns immutable native
// leases; it never reads GL pixels, creates devices, submits work or waits.
#pragma once

#include "firedodo_native_frame.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>

namespace firedodo_native
{
enum class ReflectionProbeSourcePhase { Direct, Bounce };
enum class ReflectionProbeSourceDomain { DefaultEnvironment, BoundedPbrGeometry, BoundedOpaqueGeometry,
    BoundedMaterialGeometry, BoundedFullbrightGeometry, BoundedShinyGeometry, BoundedBumpGeometry,
    BoundedEnvironmentGeometry };
enum class ReflectionProbeArtifactKind { SourceHdrFace, ClearedRadiance, Irradiance, Radiance, ClearedIrradiance };
enum class ReflectionProbeUpdateStage
{
    Idle, DirectFaces, AwaitIrradiance, AwaitIrradianceFence,
    BounceFaces, AwaitRadiance, AwaitPublication
};
enum class ReflectionProbeUpdateCheck
{
    Ready, NotReady, InvalidIdentity, InvalidConfig, InvalidArtifact,
    WrongStage, WrongFace, InvalidObservation, AliasedResource,
    StaleGeneration, InvalidFence
};

struct ReflectionProbeUpdateIdentity
{
    Id backend=0, provider=0, epoch=0, defaultProbe=0, queue=0, fence=0;
    bool valid() const
    {
        return backend && provider && epoch && defaultProbe && queue && fence;
    }
    bool operator==(const ReflectionProbeUpdateIdentity& rhs) const
    {
        return backend==rhs.backend && provider==rhs.provider && epoch==rhs.epoch &&
            defaultProbe==rhs.defaultProbe && queue==rhs.queue && fence==rhs.fence;
    }
};

struct ReflectionProbeUpdateConfig
{
    std::uint32_t resolution=128, probeLevel=0;
    bool shadows=false;
    ReflectionProbeSourceDomain sourceDomain=ReflectionProbeSourceDomain::DefaultEnvironment;
    bool valid() const
    {
        if(resolution<64 || resolution>512 || (resolution&(resolution-1)) || probeLevel>3) return false;
        if(sourceDomain==ReflectionProbeSourceDomain::DefaultEnvironment) return true;
        return (sourceDomain==ReflectionProbeSourceDomain::BoundedPbrGeometry ||
            sourceDomain==ReflectionProbeSourceDomain::BoundedOpaqueGeometry ||
            sourceDomain==ReflectionProbeSourceDomain::BoundedMaterialGeometry ||
            sourceDomain==ReflectionProbeSourceDomain::BoundedFullbrightGeometry ||
            sourceDomain==ReflectionProbeSourceDomain::BoundedShinyGeometry ||
            sourceDomain==ReflectionProbeSourceDomain::BoundedBumpGeometry ||
            sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry) && probeLevel>0 && !shadows;
    }
    std::uint32_t radianceMipLevels() const
    {
        // The stock chain is R, R/2, ..., 2. It has no 1x1 level.
        std::uint32_t count=0;
        for(auto size=resolution;size>1;size/=2) ++count;
        return count;
    }
    Extent sourceExtent() const { return {resolution*4,resolution*4}; }
    bool operator==(const ReflectionProbeUpdateConfig& rhs) const
    {
        return resolution==rhs.resolution && probeLevel==rhs.probeLevel && shadows==rhs.shadows &&
            sourceDomain==rhs.sourceDomain;
    }
};

// These are semantic render categories, not LLDrawPool integer values.
enum ReflectionProbeDefaultRenderBits : std::uint32_t
{
    ProbeSky=1u<<0, ProbeWindlightSky=1u<<1, ProbeWater=1u<<2,
    ProbeVoidWater=1u<<3, ProbeClouds=1u<<4, ProbeTerrain=1u<<5, ProbePbrOpaque=1u<<6,
    ProbeSimpleOpaque=1u<<7, ProbeSimpleMask=1u<<8, ProbeLegacyMaterial=1u<<9,
    ProbeFullbright=1u<<10, ProbeFullbrightMask=1u<<11, ProbeFullbrightShiny=1u<<12,
    ProbeBump=1u<<13, ProbePostBump=1u<<14, ProbeGrass=1u<<15, ProbeTree=1u<<16
};
constexpr std::uint32_t reflectionProbeDefaultRenderMask=
    ProbeSky|ProbeWindlightSky|ProbeWater|ProbeVoidWater|ProbeClouds|ProbeTerrain;

struct ReflectionProbeSourceProfile
{
    std::uint32_t renderMask=0;
    bool cloudsAllowed=false, starsAllowed=false, ssao=false;
    bool atmosphericsSkipped=false, waterHazeSkipped=false, localLightsAllowed=false;
    bool hdrBeforeFinalize=false;
    std::uint32_t sunShadowCascades=0;
    bool operator==(const ReflectionProbeSourceProfile& rhs) const
    {
        return renderMask==rhs.renderMask && cloudsAllowed==rhs.cloudsAllowed &&
            starsAllowed==rhs.starsAllowed && ssao==rhs.ssao &&
            atmosphericsSkipped==rhs.atmosphericsSkipped && waterHazeSkipped==rhs.waterHazeSkipped &&
            localLightsAllowed==rhs.localLightsAllowed && hdrBeforeFinalize==rhs.hdrBeforeFinalize &&
            sunShadowCascades==rhs.sunShadowCascades;
    }
};

inline ReflectionProbeSourceProfile reflectionProbeSourceProfile(
    const ReflectionProbeUpdateConfig& config,ReflectionProbeSourcePhase phase)
{
    ReflectionProbeSourceProfile profile;
    if(config.sourceDomain==ReflectionProbeSourceDomain::BoundedPbrGeometry ||
        config.sourceDomain==ReflectionProbeSourceDomain::BoundedOpaqueGeometry ||
        config.sourceDomain==ReflectionProbeSourceDomain::BoundedMaterialGeometry ||
        config.sourceDomain==ReflectionProbeSourceDomain::BoundedFullbrightGeometry ||
        config.sourceDomain==ReflectionProbeSourceDomain::BoundedShinyGeometry ||
        config.sourceDomain==ReflectionProbeSourceDomain::BoundedBumpGeometry ||
        config.sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry)
    {
        // These bounded sources contain only their explicit geometry families.
        // Its profile cannot impersonate the viewer's default environment or
        // a complete live local scene with additional pools and post passes.
        profile.renderMask=ProbePbrOpaque;
        if(config.sourceDomain==ReflectionProbeSourceDomain::BoundedOpaqueGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedMaterialGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedFullbrightGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedShinyGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedBumpGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry)
            profile.renderMask|=ProbeSimpleOpaque|ProbeSimpleMask;
        if(config.sourceDomain==ReflectionProbeSourceDomain::BoundedMaterialGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedFullbrightGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedShinyGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedBumpGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry)
            profile.renderMask|=ProbeLegacyMaterial;
        if(config.sourceDomain==ReflectionProbeSourceDomain::BoundedFullbrightGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedShinyGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedBumpGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry)
            profile.renderMask|=ProbeFullbright|ProbeFullbrightMask;
        if(config.sourceDomain==ReflectionProbeSourceDomain::BoundedShinyGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedBumpGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry)
            profile.renderMask|=ProbeFullbrightShiny;
        if(config.sourceDomain==ReflectionProbeSourceDomain::BoundedBumpGeometry ||
            config.sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry)
            profile.renderMask|=ProbeBump|ProbePostBump;
        if(config.sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry)
        {
            profile.renderMask|=ProbeSky|ProbeWindlightSky|ProbeTerrain|ProbeGrass|ProbeTree;
            profile.cloudsAllowed=phase==ReflectionProbeSourcePhase::Bounce;
            if(profile.cloudsAllowed)profile.renderMask|=ProbeClouds;
        }
        profile.atmosphericsSkipped=profile.waterHazeSkipped=true;
        profile.hdrBeforeFinalize=true;
        return profile;
    }
    profile.renderMask=reflectionProbeDefaultRenderMask;
    profile.cloudsAllowed=phase==ReflectionProbeSourcePhase::Bounce;
    profile.atmosphericsSkipped=profile.waterHazeSkipped=config.probeLevel==0;
    profile.localLightsAllowed=config.probeLevel!=0;
    profile.hdrBeforeFinalize=true;
    profile.sunShadowCascades=config.shadows ? 2u : 0u;
    return profile;
}

struct ReflectionProbeFaceObservation
{
    Id frame=0, camera=0;
    ReflectionProbeSourcePhase phase=ReflectionProbeSourcePhase::Direct;
    std::uint32_t face=0;
    Extent extent;
    std::array<float,3> origin{};
    // Original observed column-major source-eye matrices, copied per face.
    // Native clip conversion belongs to the renderer, not this policy.
    std::array<float,16> view{}, projection{};
    float nearClip=0, farClip=0;
    ReflectionProbeSourceProfile profile;
};

struct ReflectionProbeArtifactInfo
{
    ReflectionProbeUpdateIdentity identity;
    Id generation=0, resource=0;
    ReflectionProbeArtifactKind kind=ReflectionProbeArtifactKind::SourceHdrFace;
    ReflectionProbeSourcePhase phase=ReflectionProbeSourcePhase::Direct;
    std::uint32_t face=0;
    Extent extent;
    std::uint32_t mipLevels=0;
};

class ReflectionProbeGpuProducer;
class ReflectionProbeSourceBootstrapProducer;
#if defined(FIREDODO_NATIVE_PROBE_UPDATE_TEST)
class ReflectionProbeUpdateTestAccess;
#endif

// Only the native GPU producer can wrap a real resource. There is deliberately
// no public origin flag or factory which can relabel imported pixels as native.
class ReflectionProbeNativeArtifact
{
public:
    ReflectionProbeNativeArtifact()=default;
    const ReflectionProbeArtifactInfo& info() const { return mInfo; }
    const std::shared_ptr<const void>& owner() const { return mOwner; }
    bool valid() const
    {
        return mInfo.identity.valid() && mInfo.resource && mInfo.extent.valid() &&
            mInfo.mipLevels && bool(mOwner);
    }
private:
    friend class ReflectionProbeGpuProducer;
    friend class ReflectionProbeSourceBootstrapProducer;
#if defined(FIREDODO_NATIVE_PROBE_UPDATE_TEST)
    friend class ReflectionProbeUpdateTestAccess;
#endif
    ReflectionProbeNativeArtifact(ReflectionProbeArtifactInfo info,std::shared_ptr<const void> owner)
        : mInfo(std::move(info)),mOwner(std::move(owner)) {}
    ReflectionProbeArtifactInfo mInfo;
    std::shared_ptr<const void> mOwner;
};

struct ReflectionProbeFacePacket
{
    ReflectionProbeFaceObservation observation;
    ReflectionProbeNativeArtifact hdr;
    Id submittedFence=0;
};

struct ReflectionProbePublishedFace
{
    ReflectionProbeFaceObservation observation;
    Id resource=0, submittedFence=0;
};

struct ReflectionProbePublishedGeneration
{
    ReflectionProbeUpdateIdentity identity;
    ReflectionProbeUpdateConfig config;
    Id generation=0, completedFence=0;
    ReflectionProbeNativeArtifact irradiance, radiance;
    std::array<ReflectionProbePublishedFace,12> faces{};
};

struct ReflectionProbeSourceInputs
{
    ReflectionProbeNativeArtifact radiance, irradiance;
    float irradianceScale=0, radianceScale=0;
    bool ready=false;
};

class ReflectionProbeUpdatePolicy
{
public:
    ReflectionProbeUpdateCheck reset(ReflectionProbeUpdateIdentity identity,
        ReflectionProbeUpdateConfig config)
    {
        if(!identity.valid()) return ReflectionProbeUpdateCheck::InvalidIdentity;
        if(!config.valid()) return ReflectionProbeUpdateCheck::InvalidConfig;
        const bool compatible=mIdentity==identity && mConfig==config;
        const bool sameIdentity=mIdentity==identity;
        const bool sameTimeline=mIdentity.valid() && mIdentity.queue==identity.queue && mIdentity.fence==identity.fence;
        clearPending();
        if(!compatible)
        {
            mPublished.reset(); mBootstrap={};
            if(!sameIdentity) mLastGeneration=0;
            if(!sameTimeline) mCompletedFence=mLastSubmittedFence=0;
        }
        mIdentity=identity; mConfig=config;
        return ReflectionProbeUpdateCheck::Ready;
    }

    // The first native generation needs an explicitly cleared native cube.
    // Its clear submission must have retired on the same authoritative fence.
    ReflectionProbeUpdateCheck installBootstrap(const ReflectionProbeNativeArtifact& artifact,
        Id submittedFence,Id completedFence)
    {
        if(mStage!=ReflectionProbeUpdateStage::Idle || mPublished || mBootstrap.valid())
            return ReflectionProbeUpdateCheck::WrongStage;
        if(!matches(artifact,ReflectionProbeArtifactKind::ClearedRadiance,0) ||
            !radianceShape(artifact)) return ReflectionProbeUpdateCheck::InvalidArtifact;
        if(!validCompletion(completedFence) || !submittedFence || submittedFence==invalidCompletion ||
            submittedFence<mLastSubmittedFence ||
            completedFence<submittedFence) return ReflectionProbeUpdateCheck::InvalidFence;
        mBootstrap=artifact; mLastSubmittedFence=submittedFence; mCompletedFence=completedFence;
        return ReflectionProbeUpdateCheck::Ready;
    }

    ReflectionProbeUpdateCheck begin(Id generation,float resetFade)
    {
        if(!mIdentity.valid()) return ReflectionProbeUpdateCheck::InvalidIdentity;
        if(mStage!=ReflectionProbeUpdateStage::Idle) return ReflectionProbeUpdateCheck::WrongStage;
        if(!generation || generation==invalidCompletion || generation<=mLastGeneration)
            return ReflectionProbeUpdateCheck::StaleGeneration;
        if(!std::isfinite(resetFade) || resetFade<0 || resetFade>1)
            return ReflectionProbeUpdateCheck::InvalidObservation;
        const auto previous=mPublished ? mPublished->radiance : mBootstrap;
        if(!previous.valid()) return ReflectionProbeUpdateCheck::NotReady;
        mGeneration=mLastGeneration=generation; mResetFade=resetFade;
        mPriorRadiance=previous;
        mPriorIrradiance=mPublished ? mPublished->irradiance : ReflectionProbeNativeArtifact{};
        mStage=ReflectionProbeUpdateStage::DirectFaces;
        return ReflectionProbeUpdateCheck::Ready;
    }

    ReflectionProbeUpdateCheck canAcceptFace(const ReflectionProbeFaceObservation& observation) const
    {
        if(mStage!=ReflectionProbeUpdateStage::DirectFaces &&
            mStage!=ReflectionProbeUpdateStage::BounceFaces) return ReflectionProbeUpdateCheck::WrongStage;
        const auto phase=mStage==ReflectionProbeUpdateStage::DirectFaces ?
            ReflectionProbeSourcePhase::Direct : ReflectionProbeSourcePhase::Bounce;
        const auto face=mFaceCount%6;
        if(observation.phase!=phase || observation.face!=face)
            return ReflectionProbeUpdateCheck::WrongFace;
        if(!validObservation(observation,phase)) return ReflectionProbeUpdateCheck::InvalidObservation;
        return ReflectionProbeUpdateCheck::Ready;
    }

    ReflectionProbeUpdateCheck acceptFace(const ReflectionProbeFaceObservation& observation,
        const ReflectionProbeNativeArtifact& artifact,Id submittedFence)
    {
        const auto check=canAcceptFace(observation);
        if(check!=ReflectionProbeUpdateCheck::Ready) return check;
        const auto phase=observation.phase;
        const auto face=observation.face;
        if(!matches(artifact,ReflectionProbeArtifactKind::SourceHdrFace,mGeneration) ||
            artifact.info().phase!=phase || artifact.info().face!=face ||
            artifact.info().mipLevels!=1 || !sameExtent(artifact.info().extent,observation.extent))
            return ReflectionProbeUpdateCheck::InvalidArtifact;
        if(aliases(artifact.info().resource)) return ReflectionProbeUpdateCheck::AliasedResource;
        if(!validSubmission(submittedFence)) return ReflectionProbeUpdateCheck::InvalidFence;
        mFaces[mFaceCount++]={observation,artifact,submittedFence};
        mLastSubmittedFence=submittedFence;
        if(mFaceCount==6) mStage=ReflectionProbeUpdateStage::AwaitIrradiance;
        else if(mFaceCount==12) mStage=ReflectionProbeUpdateStage::AwaitRadiance;
        return ReflectionProbeUpdateCheck::Ready;
    }

    ReflectionProbeUpdateCheck attachIrradiance(const ReflectionProbeNativeArtifact& artifact,
        Id submittedFence)
    {
        if(mStage!=ReflectionProbeUpdateStage::AwaitIrradiance) return ReflectionProbeUpdateCheck::WrongStage;
        if(!matches(artifact,ReflectionProbeArtifactKind::Irradiance,mGeneration) ||
            !sameExtent(artifact.info().extent,{16,16}) || artifact.info().mipLevels!=1)
            return ReflectionProbeUpdateCheck::InvalidArtifact;
        if(aliases(artifact.info().resource)) return ReflectionProbeUpdateCheck::AliasedResource;
        if(!validSubmission(submittedFence)) return ReflectionProbeUpdateCheck::InvalidFence;
        mIrradiance=artifact; mIrradianceFence=mLastSubmittedFence=submittedFence;
        mStage=ReflectionProbeUpdateStage::AwaitIrradianceFence;
        return ReflectionProbeUpdateCheck::Ready;
    }

    ReflectionProbeUpdateCheck advance(Id completedFence)
    {
        if(!mIdentity.valid()) return ReflectionProbeUpdateCheck::InvalidIdentity;
        if(!validCompletion(completedFence)) return ReflectionProbeUpdateCheck::InvalidFence;
        mCompletedFence=completedFence;
        if(mStage==ReflectionProbeUpdateStage::AwaitIrradianceFence)
        {
            if(completedFence<mIrradianceFence) return ReflectionProbeUpdateCheck::NotReady;
            mStage=ReflectionProbeUpdateStage::BounceFaces;
        }
        return ReflectionProbeUpdateCheck::Ready;
    }

    ReflectionProbeUpdateCheck attachRadiance(const ReflectionProbeNativeArtifact& artifact,
        Id submittedFence)
    {
        if(mStage!=ReflectionProbeUpdateStage::AwaitRadiance) return ReflectionProbeUpdateCheck::WrongStage;
        if(!matches(artifact,ReflectionProbeArtifactKind::Radiance,mGeneration) || !radianceShape(artifact))
            return ReflectionProbeUpdateCheck::InvalidArtifact;
        if(aliases(artifact.info().resource)) return ReflectionProbeUpdateCheck::AliasedResource;
        if(!validSubmission(submittedFence)) return ReflectionProbeUpdateCheck::InvalidFence;
        mRadiance=artifact; mRadianceFence=mLastSubmittedFence=submittedFence;
        mStage=ReflectionProbeUpdateStage::AwaitPublication;
        return ReflectionProbeUpdateCheck::Ready;
    }

    ReflectionProbeUpdateCheck publish(Id completedFence)
    {
        if(mStage!=ReflectionProbeUpdateStage::AwaitPublication) return ReflectionProbeUpdateCheck::WrongStage;
        if(!validCompletion(completedFence)) return ReflectionProbeUpdateCheck::InvalidFence;
        mCompletedFence=completedFence;
        if(completedFence<mRadianceFence || completedFence<mIrradianceFence)
            return ReflectionProbeUpdateCheck::NotReady;
        auto result=std::make_shared<ReflectionProbePublishedGeneration>();
        result->identity=mIdentity; result->config=mConfig;
        result->generation=mGeneration; result->completedFence=completedFence;
        result->irradiance=mIrradiance; result->radiance=mRadiance;
        for(unsigned index=0;index<12;++index)
            result->faces[index]={mFaces[index].observation,mFaces[index].hdr.info().resource,
                mFaces[index].submittedFence};
        mPublished=std::move(result);
        mBootstrap={};
        clearPending();
        return ReflectionProbeUpdateCheck::Ready;
    }

    // Cancellation consumes the generation number; stale asynchronous callbacks
    // cannot repopulate it. Existing published ownership remains intact.
    // The GPU producer separately retains every submitted resource until its
    // real queue fence retires, including canceled work and old device epochs.
    void cancelPending() { clearPending(); }
    ReflectionProbeUpdateStage stage() const { return mStage; }
    Id generation() const { return mGeneration; }
    Id lastGeneration() const { return mLastGeneration; }
    Id lastSubmittedFence() const { return mLastSubmittedFence; }
    Id completedFence() const { return mCompletedFence; }
    unsigned faceCount() const { return mFaceCount; }
    const ReflectionProbeUpdateIdentity& identity() const { return mIdentity; }
    const ReflectionProbeUpdateConfig& config() const { return mConfig; }
    std::shared_ptr<const ReflectionProbePublishedGeneration> published() const { return mPublished; }

    ReflectionProbeSourceInputs source() const
    {
        ReflectionProbeSourceInputs result;
        if(mStage!=ReflectionProbeUpdateStage::DirectFaces &&
            mStage!=ReflectionProbeUpdateStage::BounceFaces) return result;
        const bool bounce=mStage==ReflectionProbeUpdateStage::BounceFaces;
        result.radiance=mPriorRadiance;
        result.irradiance=bounce ? mIrradiance : mPriorIrradiance;
        result.irradianceScale=bounce ? mResetFade : 0.f;
        result.radianceScale=(bounce ? 1.f : .5f)*mResetFade;
        result.ready=result.radiance.valid() && (!bounce || result.irradiance.valid());
        return result;
    }

private:
    static bool sameExtent(Extent a,Extent b) { return a.width==b.width && a.height==b.height; }
    static bool nonsingular(const std::array<float,16>& matrix)
    {
        double values[4][4]{};
        for(unsigned row=0;row<4;++row) for(unsigned col=0;col<4;++col)
        {
            const auto value=matrix[col*4+row];
            if(!std::isfinite(value)) return false;
            values[row][col]=value;
        }
        for(unsigned column=0;column<4;++column)
        {
            unsigned pivot=column;
            for(unsigned row=column+1;row<4;++row)
                if(std::abs(values[row][column])>std::abs(values[pivot][column])) pivot=row;
            if(std::abs(values[pivot][column])<1.e-15) return false;
            if(pivot!=column) for(unsigned col=column;col<4;++col)
                std::swap(values[pivot][col],values[column][col]);
            for(unsigned row=column+1;row<4;++row)
            {
                const auto factor=values[row][column]/values[column][column];
                for(unsigned col=column;col<4;++col) values[row][col]-=factor*values[column][col];
            }
        }
        return true;
    }
    bool validObservation(const ReflectionProbeFaceObservation& value,ReflectionProbeSourcePhase phase) const
    {
        if(!value.frame || !value.camera || !sameExtent(value.extent,mConfig.sourceExtent()) ||
            !std::isfinite(value.nearClip) || !std::isfinite(value.farClip) ||
            value.nearClip<=0 || value.farClip<=value.nearClip ||
            !(value.profile==reflectionProbeSourceProfile(mConfig,phase)) ||
            !nonsingular(value.view) || !nonsingular(value.projection)) return false;
        for(float axis:value.origin) if(!std::isfinite(axis)) return false;
        return !mFaceCount || value.frame>=mFaces[mFaceCount-1].observation.frame;
    }
    bool matches(const ReflectionProbeNativeArtifact& artifact,ReflectionProbeArtifactKind kind,Id generation) const
    {
        return artifact.valid() && artifact.info().identity==mIdentity &&
            artifact.info().kind==kind && artifact.info().generation==generation;
    }
    bool radianceShape(const ReflectionProbeNativeArtifact& artifact) const
    {
        return sameExtent(artifact.info().extent,{mConfig.resolution,mConfig.resolution}) &&
            artifact.info().mipLevels==mConfig.radianceMipLevels();
    }
    bool aliases(Id resource) const
    {
        if((mPriorRadiance.valid() && mPriorRadiance.info().resource==resource) ||
            (mPriorIrradiance.valid() && mPriorIrradiance.info().resource==resource) ||
            (mIrradiance.valid() && mIrradiance.info().resource==resource) ||
            (mRadiance.valid() && mRadiance.info().resource==resource)) return true;
        for(unsigned index=0;index<mFaceCount;++index)
            if(mFaces[index].hdr.info().resource==resource) return true;
        return false;
    }
    bool validCompletion(Id value) const
    {
        return value!=invalidCompletion && value>=mCompletedFence;
    }
    bool validSubmission(Id value) const
    {
        return value && value!=invalidCompletion && value>=mLastSubmittedFence && value>mCompletedFence;
    }
    void clearPending()
    {
        mStage=ReflectionProbeUpdateStage::Idle; mGeneration=0; mFaceCount=0;
        mIrradianceFence=mRadianceFence=0; mResetFade=0; mFaces={};
        mPriorRadiance={}; mPriorIrradiance={}; mIrradiance={}; mRadiance={};
    }

    ReflectionProbeUpdateIdentity mIdentity;
    ReflectionProbeUpdateConfig mConfig;
    ReflectionProbeUpdateStage mStage=ReflectionProbeUpdateStage::Idle;
    Id mGeneration=0,mLastGeneration=0,mCompletedFence=0,mLastSubmittedFence=0;
    Id mIrradianceFence=0,mRadianceFence=0;
    float mResetFade=0;
    unsigned mFaceCount=0;
    ReflectionProbeNativeArtifact mBootstrap,mPriorRadiance,mPriorIrradiance,mIrradiance,mRadiance;
    std::array<ReflectionProbeFacePacket,12> mFaces{};
    std::shared_ptr<const ReflectionProbePublishedGeneration> mPublished;
};
}
