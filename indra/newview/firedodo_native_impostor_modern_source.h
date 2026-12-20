// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_pbr_lighting.h"
#include "firedodo_native_probe_ordinary.h"
#include "firedodo_native_impostor_depth.h"
#include "firedodo_native_lighting_projection.h"
#include <cstddef>
#include <memory>

namespace firedodo_native
{
struct ReflectionProbeGpuSourceInputs;
struct ImpostorModernSourceNativeFactory;
struct ImpostorCompletedProbeFactory;
struct NativeProbeOrdinaryResolution;

struct ImpostorModernSourceNativeRevision
{
    ReflectionProbeUpdateIdentity identity;
    Id generation=0,radiance=0,irradiance=0,completedFence=0;
    bool valid() const
    {
        return identity.valid() && generation && generation!=invalidCompletion && radiance && irradiance &&
            radiance!=irradiance && completedFence && completedFence!=invalidCompletion;
    }
};

// A source-only retained publication. The portable capture core can inspect
// producer metadata without depending on D3D. Only the GPU-side factory admits
// actual same-device native cubes; no CPU image bank can create this binding.
class ImpostorModernSourceNativeInputs
{
    struct CompletedSelection
    {
        ProbeOrdinarySelectionObservation selection;
        std::array<float,16> projectionGL{};
        std::array<Id,4> identity{};
        Id sourceEpoch=0;
        std::vector<std::shared_ptr<const ReflectionProbePublishedGeneration>> publications;
        std::shared_ptr<const NativeProbeOrdinaryResolution> resolution;
    };
    ReflectionProbeSourceInputs mMetadata;
    std::shared_ptr<const ReflectionProbePublishedGeneration> mPublication;
    std::shared_ptr<const ReflectionProbeGpuSourceInputs> mGpuInputs;
    std::size_t mGpuHandleBytes=0;
    std::shared_ptr<const CompletedSelection> mCompleted;
    friend struct ImpostorModernSourceNativeFactory;
    friend struct ImpostorCompletedProbeFactory;

    static ImpostorDepthCamera completedCamera(const CompletedSelection& frozen)
    {
        ImpostorDepthCamera camera;camera.enabled=true;camera.frame=frozen.selection.frame;camera.extent={1,1};
        for(unsigned row=0;row<4;++row)for(unsigned column=0;column<4;++column)
        {
            camera.projection[row*4+column]=frozen.projectionGL[column*4+row];
            camera.view[row*4+column]=frozen.selection.view[column*4+row];
        }
        for(unsigned column=0;column<4;++column)
            camera.projection[8+column]=.5f*camera.projection[8+column]+.5f*camera.projection[12+column];
        return camera;
    }

    static bool sameArtifact(const ReflectionProbeNativeArtifact& a,const ReflectionProbeNativeArtifact& b)
    {
        if(!a.valid() || !b.valid() || a.owner().get()!=b.owner().get() ||
            a.owner().owner_before(b.owner()) || b.owner().owner_before(a.owner())) return false;
        const auto& x=a.info(); const auto& y=b.info();
        return x.identity==y.identity && x.generation==y.generation && x.resource==y.resource &&
            x.kind==y.kind && x.phase==y.phase && x.face==y.face &&
            x.extent.width==y.extent.width && x.extent.height==y.extent.height && x.mipLevels==y.mipLevels;
    }
public:
    bool empty() const
    {
        return !mPublication && !mGpuInputs && !mCompleted && !mGpuHandleBytes && !mMetadata.ready &&
            !mMetadata.radiance.valid() && !mMetadata.irradiance.valid() &&
            mMetadata.radianceScale==0 && mMetadata.irradianceScale==0;
    }
    bool valid() const
    {
        if(!mPublication || !mGpuInputs || !mGpuHandleBytes || !mMetadata.ready || !mPublication->identity.valid() ||
            !mPublication->config.valid() || !mPublication->generation ||
            mPublication->generation==invalidCompletion || !mPublication->completedFence ||
            mPublication->completedFence==invalidCompletion ||
            !std::isfinite(mMetadata.radianceScale) || mMetadata.radianceScale<0 || mMetadata.radianceScale>64 ||
            !std::isfinite(mMetadata.irradianceScale) || mMetadata.irradianceScale<0 || mMetadata.irradianceScale>64 ||
            !sameArtifact(mMetadata.radiance,mPublication->radiance) ||
            !sameArtifact(mMetadata.irradiance,mPublication->irradiance)) return false;
        if(mCompleted)
        {
            const auto& frozen=*mCompleted;
            if(!frozen.selection.valid() || frozen.selection.spatial.cubeIndices().size()>9 ||
                !probeOrdinaryViewValid(frozen.projectionGL) || !frozen.sourceEpoch ||
                frozen.sourceEpoch==invalidCompletion || !frozen.resolution ||
                !completedCamera(frozen).valid() ||
                frozen.publications.size()!=frozen.selection.spatial.cubeIndices().size() ||
                frozen.publications.empty() || frozen.publications[0].get()!=mPublication.get())return false;
            for(Id value:frozen.identity)if(!value || value==invalidCompletion)return false;
            for(std::size_t index=0;index<frozen.publications.size();++index)
            {
                const auto& publication=frozen.publications[index];
                const auto cube=frozen.selection.spatial.cubeIndices()[index];
                if(!publication || !publication->identity.valid() || !publication->generation ||
                    publication->generation==invalidCompletion || !publication->completedFence ||
                    publication->completedFence==invalidCompletion ||
                    !probeOrdinaryMixedPublicationProfile(mPublication->config,publication->config,cube))return false;
                bool selected=false;
                for(const auto& row:frozen.selection.rows)if(row.cubeIndex==static_cast<std::int32_t>(cube))
                    selected=row.sourceSerial==publication->identity.defaultProbe;
                if(!selected || !publication->radiance.valid() || !publication->irradiance.valid())return false;
            }
            const auto& global=frozen.selection.spatial.volume().influences()[0];
            if(frozen.selection.spatial.probeLevel()!=mPublication->config.probeLevel ||
                mMetadata.radianceScale!=global.parameters[1] || mMetadata.irradianceScale!=global.parameters[0])return false;
        }
        const auto& rad=mMetadata.radiance.info(); const auto& irr=mMetadata.irradiance.info();
        const auto& radOwner=mMetadata.radiance.owner(); const auto& irrOwner=mMetadata.irradiance.owner();
        return rad.identity==mPublication->identity && irr.identity==mPublication->identity &&
            rad.generation==mPublication->generation && irr.generation==mPublication->generation &&
            rad.kind==ReflectionProbeArtifactKind::Radiance && rad.phase==ReflectionProbeSourcePhase::Bounce &&
            irr.kind==ReflectionProbeArtifactKind::Irradiance && irr.phase==ReflectionProbeSourcePhase::Direct &&
            !rad.face && !irr.face && rad.extent.width==mPublication->config.resolution &&
            rad.extent.height==mPublication->config.resolution &&
            rad.mipLevels==mPublication->config.radianceMipLevels() &&
            irr.extent.width==16 && irr.extent.height==16 && irr.mipLevels==1 &&
            rad.resource!=irr.resource && radOwner.get()!=irrOwner.get() &&
            (radOwner.owner_before(irrOwner) || irrOwner.owner_before(radOwner));
    }
    bool validFor(Id frame,const TerrainPbrLightingSnapshot& pbr) const
    {
        if(!valid() || !pbr.probesEnabled || pbr.class2CpuSky || !pbr.validFor(frame,&mMetadata))return false;
        if(!mCompleted)return true;
        const auto& spatial=mCompleted->selection.spatial;const auto& global=spatial.volume().influences()[0];
        return spatial.validFor(frame) && pbr.inverseProjection==terrainLightingInverseProjection(mCompleted->projectionGL) &&
            pbr.environmentTransform==spatial.environmentTransform() &&
            pbr.maxProbeLod==static_cast<float>(mPublication->config.radianceMipLevels()-1) &&
            pbr.radianceScale==global.parameters[1] && pbr.irradianceScale==global.parameters[0] &&
            pbr.defaultProbeRadius==global.sphere[3] &&
            std::equal(pbr.defaultProbeCenterEye.begin(),pbr.defaultProbeCenterEye.end(),global.sphere.begin());
    }
    bool completedSpatial() const {return bool(mCompleted);}
    const ProbeOrdinarySelectionObservation* completedSelection() const
    {return mCompleted?&mCompleted->selection:nullptr;}
    const std::array<float,16>* completedProjectionGL() const
    {return mCompleted?&mCompleted->projectionGL:nullptr;}
    const std::shared_ptr<const NativeProbeOrdinaryResolution>& completedResolution() const
    {static const std::shared_ptr<const NativeProbeOrdinaryResolution> empty;return mCompleted?mCompleted->resolution:empty;}
    template<class Identity> bool sourceScopeMatches(const Identity& identity,Id sourceEpoch) const
    {
        return valid() && mCompleted && identity.valid() && sourceEpoch==mCompleted->sourceEpoch &&
            mCompleted->identity==std::array<Id,4>{{identity.avatar,identity.resource,identity.generation,identity.backend}};
    }
    bool sourceCameraMatches(const ImpostorDepthCamera& camera) const
    {
        if(!valid() || !mCompleted || !camera.enabled || !camera.valid() ||
            camera.frame!=mCompleted->selection.frame)return false;
        const auto expected=completedCamera(*mCompleted);
        return expected.projection==camera.projection && expected.view==camera.view;
    }
    // The two physical eye invocations freeze one publication, while each may
    // retain its own actually observed source camera, environment and scales.
    bool samePublication(const ImpostorModernSourceNativeInputs& other) const
    {
        if(empty() || other.empty()) return empty() && other.empty();
        if(mCompleted || other.mCompleted)
            return valid() && other.valid() && mCompleted && other.mCompleted && mCompleted.get()==other.mCompleted.get() &&
                !mCompleted.owner_before(other.mCompleted) && !other.mCompleted.owner_before(mCompleted);
        return valid() && other.valid() && mPublication.get()==other.mPublication.get() &&
            !mPublication.owner_before(other.mPublication) && !other.mPublication.owner_before(mPublication) &&
            sameArtifact(mMetadata.radiance,other.mMetadata.radiance) &&
            sameArtifact(mMetadata.irradiance,other.mMetadata.irradiance);
    }
    const ReflectionProbeSourceInputs& metadata() const { return mMetadata; }
    ImpostorModernSourceNativeRevision revision() const
    {
        if(!valid()) return {};
        return {mPublication->identity,mPublication->generation,mMetadata.radiance.info().resource,
            mMetadata.irradiance.info().resource,mPublication->completedFence};
    }
    // Logical immutable handle storage only. Native texture pixels remain GPU
    // resources and are never charged as imported CPU probe image banks.
    std::size_t retainedCpuBytes() const { return mGpuHandleBytes; }
    const std::shared_ptr<const ReflectionProbePublishedGeneration>& publication() const { return mPublication; }
    const ReflectionProbeGpuSourceInputs* gpuInputs() const { return mGpuInputs.get(); }
};
}
