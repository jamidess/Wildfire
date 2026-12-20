// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Stable manager-source identity -> completed native publication resolution.
// No device creation, image upload, command recording, submission or wait.
#pragma once

#include "firedodo_native_probe_pbr_capture.h"
#include "firedodo_native_probe_default_capture.h"
#include "firedodo_native_probe_source_spatial_resources.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace firedodo_native
{
enum class NativeProbeRegistryCheck
{
    Ready,NotReady,InvalidScope,InvalidSource,InvalidPublication,InvalidCapture,
    InvalidCallback,Incompatible,Duplicate,StaleGeneration,AliasedResource,Limit
};
enum class NativeProbeDependencyState { Missing,Bootstrap,Complete,Stale };

// Every registry entry is a complete pair. The current producer's phase-dependent pair
// instead lives in updating, never in a fabricated PublishedGeneration.
struct NativeProbeSourceResolution
{
    ProbeSourceIdentity source;
    ReflectionProbeUpdateIdentity producerIdentity;
    ReflectionProbeUpdateConfig config;
    Id generation=0;
    SpatialProbeVolumeSnapshot volume;
    std::vector<ProbeSourceIdentity> sources;
    std::vector<NativeSpatialProbeElement> elements;
    ReflectionProbeGpuSourceInputs updating;
    // Retain an authoritative prior complete pair only when its own row is
    // absent. It is validation evidence, never an extra sampled bank element.
    ReflectionProbeNativeGeneration updatingPublication;
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    bool ready() const
    {
        return source.valid() && producerIdentity.valid() && generation && generation!=invalidCompletion &&
            config.valid() && volume.ready() && sources.size()==volume.cubeIndices().size() &&
            volume.probeLevel()==config.probeLevel && producerIdentity.defaultProbe==source.sourceSerial &&
            elements.size()==sources.size() && !elements.empty() && updating.matchesDevice(device.Get()) &&
            updating.matchesIdentity(producerIdentity) && queue &&
            ((!updatingPublication.witness && updatingPublication.radiance.empty() && updatingPublication.irradiance.empty()) ||
                updatingPublication.valid());
    }
};

// An ordinary main-view selection has no updating producer, source phase or
// feedback scales. All pairs retain their independently completed witnesses.
struct NativeProbeOrdinaryResolution
{
private:
    struct Origin
    {
        ProbeOrdinarySelectionObservation selection;
        std::vector<NativeSpatialProbeElement> elements;
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    };
    std::shared_ptr<const Origin> mOrigin;
    friend class NativeProbePublicationRegistry;
public:
    ProbeOrdinarySelectionObservation selection;
    std::vector<NativeSpatialProbeElement> elements;
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    bool ready() const
    {
        if(!mOrigin || !selection.valid() || !device || !queue || elements.empty() ||
            device.Get()!=mOrigin->device.Get() || queue.Get()!=mOrigin->queue.Get() ||
            selection.frame!=mOrigin->selection.frame || selection.revision!=mOrigin->selection.revision ||
            selection.managerEpoch!=mOrigin->selection.managerEpoch || selection.view!=mOrigin->selection.view ||
            selection.rows!=mOrigin->selection.rows ||
            selection.spatial.probeLevel()!=mOrigin->selection.spatial.probeLevel() ||
            selection.spatial.environmentTransform()!=mOrigin->selection.spatial.environmentTransform() ||
            selection.spatial.cubeIndices()!=mOrigin->selection.spatial.cubeIndices() ||
            selection.spatial.volumeBytes()!=mOrigin->selection.spatial.volumeBytes() ||
            selection.spatial.volume().frame()!=mOrigin->selection.spatial.volume().frame() ||
            selection.spatial.volume().revision()!=mOrigin->selection.spatial.volume().revision() ||
            selection.spatial.volume().resource()!=mOrigin->selection.spatial.volume().resource() ||
            selection.spatial.volume().arrayCubes()!=mOrigin->selection.spatial.volume().arrayCubes() ||
            selection.spatial.volume().buckets()!=mOrigin->selection.spatial.volume().buckets() ||
            selection.spatial.volume().influences().size()!=mOrigin->selection.spatial.volume().influences().size() ||
            elements.size()!=mOrigin->elements.size() ||
            elements.size()!=selection.spatial.cubeIndices().size() || !elements[0].publication.witness)
            return false;
        for(std::size_t index=0;index<selection.spatial.volume().influences().size();++index)
        {
            const auto& actual=selection.spatial.volume().influences()[index];
            const auto& original=mOrigin->selection.spatial.volume().influences()[index];
            if(actual.box!=original.box || actual.sphere!=original.sphere || actual.parameters!=original.parameters ||
                actual.index!=original.index || actual.neighbors!=original.neighbors)return false;
        }
        const auto& defaults=elements[0].publication.witness->config;
        if(defaults.probeLevel!=selection.spatial.probeLevel())return false;
        for(std::size_t index=0;index<elements.size();++index)
        {
            const auto& element=elements[index];
            const auto& original=mOrigin->elements[index];
            if(element.cubeIndex!=selection.spatial.cubeIndices()[index] || !element.sourceBootstrap.empty() ||
                element.cubeIndex!=original.cubeIndex || !(element.expectedIdentity==original.expectedIdentity) ||
                element.publication.witness.get()!=original.publication.witness.get() ||
                element.publication.witness.owner_before(original.publication.witness) ||
                original.publication.witness.owner_before(element.publication.witness) ||
                !element.publication.radiance.matches(original.publication.radiance.artifact()) ||
                !element.publication.irradiance.matches(original.publication.irradiance.artifact()) ||
                !element.publication.valid() || !probeOrdinaryMixedPublicationProfile(defaults,
                    element.publication.witness->config,element.cubeIndex) ||
                !(element.expectedIdentity==element.publication.witness->identity) ||
                !element.publication.radiance.matchesDevice(device.Get()) ||
                !element.publication.irradiance.matchesDevice(device.Get()))return false;
            bool sourceMatches=false;
            for(const auto& row:selection.rows)if(row.cubeIndex==static_cast<std::int32_t>(element.cubeIndex))
                sourceMatches=row.sourceSerial==element.expectedIdentity.defaultProbe;
            if(!sourceMatches)return false;
        }
        return true;
    }
};

class NativeProbePublicationRegistry
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    struct Entry
    {
        ProbeSourceIdentity source;
        ReflectionProbeUpdateIdentity producer;
        ReflectionProbeUpdateConfig config;
        ReflectionProbeNativeGeneration publication;
        ReflectionProbeNativeSourceBootstrap sourceBootstrap;
    };
    Com<ID3D12Device> mDevice;
    Com<ID3D12CommandQueue> mQueue;
    Id mBackend=0,mProvider=0,mManagerEpoch=0,mQueueIdentity=0,mCompletedPolicyRevision=0;
    std::vector<Entry> mEntries;

    static NativeProbeRegistryCheck result(NativeProbeRegistryCheck value,const char* reason,
        std::string* diagnostic)
    { if(diagnostic) *diagnostic=reason; return value; }
    static bool validId(Id value) { return value && value!=invalidCompletion; }
    static Id identity(IUnknown* object)
    {
        Com<IUnknown> canonical;
        return object && SUCCEEDED(object->QueryInterface(IID_PPV_ARGS(&canonical)))?
            static_cast<Id>(reinterpret_cast<std::uintptr_t>(canonical.Get())):0;
    }
    static bool sameD3D12Device(ID3D12Device* a,ID3D12Device* b)
    {
        if(!a || !b) return false;
        if(a==b) return true;
        Com<IUnknown> unkA,unkB;
        if(SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&unkA))) &&
           SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&unkB))) &&
           unkA.Get()==unkB.Get()) return true;
        if(FAILED(a->GetDeviceRemovedReason()) || FAILED(b->GetDeviceRemovedReason())) return false;
        const LUID luidA=a->GetAdapterLuid();
        const LUID luidB=b->GetAdapterLuid();
        return luidA.LowPart==luidB.LowPart && luidA.HighPart==luidB.HighPart;
    }
    static bool completeIdentity(const ReflectionProbeUpdateIdentity& value)
    {
        const Id values[]{value.backend,value.provider,value.epoch,value.defaultProbe,value.queue,value.fence};
        for(Id item:values) if(!validId(item)) return false;
        return true;
    }
    bool producerMatches(const ReflectionProbeUpdateIdentity& producer,const ProbeSourceIdentity& source) const
    {
        return completeIdentity(producer) && source.valid() && source.managerEpoch==mManagerEpoch &&
            producer.backend==mBackend && producer.provider==mProvider && producer.queue==mQueueIdentity &&
            producer.defaultProbe==source.sourceSerial;
    }
    bool validBootstrap(const ProbeSourceIdentity& source,const ReflectionProbeUpdateConfig& config,
        const ReflectionProbeNativeSourceBootstrap& bootstrap) const
    {
        return source.valid() && source.managerEpoch==mManagerEpoch &&
            source.sourceSerial!=bootstrap.identity().defaultProbe &&
            reflectionProbeSourceBootstrapCompatible(bootstrap,mDevice.Get(),mQueueIdentity,mBackend,mProvider,mManagerEpoch,config);
    }
    static bool sameVolume(const WaterProbeVolumeSnapshot& left,const WaterProbeVolumeSnapshot& right)
    {
        if(!left.ready() || !right.ready() || left.frame()!=right.frame() || left.revision()!=right.revision() ||
            left.resource()!=right.resource() || left.arrayCubes()!=right.arrayCubes() ||
            left.buckets()!=right.buckets() || left.influences().size()!=right.influences().size()) return false;
        for(std::size_t index=0;index<left.influences().size();++index)
        {
            const auto& a=left.influences()[index]; const auto& b=right.influences()[index];
            if(a.box!=b.box || a.sphere!=b.sphere || a.parameters!=b.parameters ||
                a.index!=b.index || a.neighbors!=b.neighbors) return false;
        }
        return true;
    }
    static bool emptyCpuCube(const WaterProbeSnapshot& value)
    {
        return !value.frame() && !value.revision() && !value.resource() && !value.arrayCubes() && value.mips().empty();
    }
    static bool validObservation(const ReflectionProbeFaceObservation& observation,
        const ReflectionProbeUpdateConfig& config,unsigned face,ReflectionProbeSourcePhase phase)
    {
        const auto extent=config.sourceExtent();
        if(!validId(observation.frame) || !validId(observation.camera) || observation.face!=face ||
            observation.phase!=phase || observation.extent.width!=extent.width ||
            observation.extent.height!=extent.height ||
            !(observation.profile==reflectionProbeSourceProfile(config,phase)) ||
            !std::isfinite(observation.nearClip) || !std::isfinite(observation.farClip) ||
            observation.nearClip<=0 || observation.farClip<=observation.nearClip ||
            !reflectionProbeSourceMatrixValid(observation.view) ||
            !reflectionProbeSourceMatrixValid(observation.projection)) return false;
        for(float value:observation.origin) if(!std::isfinite(value)) return false;
        return true;
    }
    bool validPublication(const ProbeSourceIdentity& source,const ReflectionProbeUpdateIdentity& producer,
        const ReflectionProbeUpdateConfig& config,const ReflectionProbeNativeGeneration& publication) const
    {
        if(!producerMatches(producer,source) || !config.valid() || !publication.valid() ||
            !(publication.witness->identity==producer) || !(publication.witness->config==config) ||
            !validId(publication.witness->generation) || !validId(publication.witness->completedFence) ||
            !publication.radiance.matchesDevice(mDevice.Get()) || !publication.irradiance.matchesDevice(mDevice.Get()) ||
            !publication.radiance.matches(publication.witness->radiance) ||
            !publication.irradiance.matches(publication.witness->irradiance)) return false;
        const auto& rad=publication.radiance.info(); const auto& irr=publication.irradiance.info();
        const auto& radOwner=publication.witness->radiance.owner();
        const auto& irrOwner=publication.witness->irradiance.owner();
        if(!(rad.identity==producer) || !(irr.identity==producer) ||
            rad.generation!=publication.witness->generation || irr.generation!=publication.witness->generation ||
            rad.kind!=ReflectionProbeArtifactKind::Radiance || rad.phase!=ReflectionProbeSourcePhase::Bounce ||
            irr.kind!=ReflectionProbeArtifactKind::Irradiance || irr.phase!=ReflectionProbeSourcePhase::Direct ||
            rad.face || irr.face || rad.extent.width!=config.resolution || rad.extent.height!=config.resolution ||
            rad.mipLevels!=config.radianceMipLevels() || irr.extent.width!=16 || irr.extent.height!=16 || irr.mipLevels!=1 ||
            rad.resource==irr.resource || radOwner.get()==irrOwner.get() ||
            (!radOwner.owner_before(irrOwner) && !irrOwner.owner_before(radOwner)) ||
            identity(publication.radiance.resource())==identity(publication.irradiance.resource()) ||
            publication.radiance.srv().Format!=publication.irradiance.srv().Format) return false;
        Id lastFence=0;
        const auto& faces=publication.witness->faces;
        for(std::size_t index=0;index<faces.size();++index)
        {
            const auto& face=faces[index];
            const auto phase=index<6?ReflectionProbeSourcePhase::Direct:ReflectionProbeSourcePhase::Bounce;
            if(!validId(face.resource) || !validId(face.submittedFence) || face.submittedFence<=lastFence ||
                face.submittedFence>=publication.witness->completedFence ||
                face.resource==rad.resource || face.resource==irr.resource ||
                !validObservation(face.observation,config,static_cast<unsigned>(index%6),phase)) return false;
            for(std::size_t prior=0;prior<index;++prior) if(faces[prior].resource==face.resource) return false;
            lastFence=face.submittedFence;
        }
        return true;
    }
    bool validCapture(const ProbePbrCapturedFace& face) const
    {
        const auto& source=face.source; const auto& config=face.config;
        const bool environment=config.sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;
        const bool bump=environment || config.sourceDomain==ReflectionProbeSourceDomain::BoundedBumpGeometry;
        const bool shiny=bump || config.sourceDomain==ReflectionProbeSourceDomain::BoundedShinyGeometry;
        const bool fullbright=shiny || config.sourceDomain==ReflectionProbeSourceDomain::BoundedFullbrightGeometry;
        const bool materials=fullbright || config.sourceDomain==ReflectionProbeSourceDomain::BoundedMaterialGeometry;
        const bool mixed=materials || config.sourceDomain==ReflectionProbeSourceDomain::BoundedOpaqueGeometry;
        if(!validId(face.ticket) || !source.valid() || source.defaultEnvironment ||
            source.identity.managerEpoch!=mManagerEpoch || !config.valid() ||
            (!mixed && config.sourceDomain!=ReflectionProbeSourceDomain::BoundedPbrGeometry) ||
            config.resolution!=source.resolution || !face.selection.valid() ||
            !(face.selection.source==source) || face.selection.frame!=source.frame ||
            face.selection.managerEpoch!=mManagerEpoch || face.selection.view!=face.camera.view ||
            !validObservation(face.camera,config,source.face,source.phase) ||
            face.camera.frame!=source.frame || face.camera.origin!=source.origin ||
            face.camera.nearClip!=source.nearClip ||
            face.camera.extent.width!=source.sourceExtent.width ||
            face.camera.extent.height!=source.sourceExtent.height || !face.lightingObserved ||
            !face.spatial.validFor(source.frame) || face.spatial.revision()!=face.selection.revision ||
            face.spatial.probeLevel()!=config.probeLevel ||
            !sameVolume(face.spatial.volume(),face.selection.volume) ||
            face.spatial.environmentTransform()!=face.pbr.environmentTransform ||
            !face.lighting.valid() || face.lighting.preExposure!=1.f ||
            (face.lighting.classicMode!=0.f && face.lighting.classicMode!=1.f) ||
            !ProbeSourcePayloadLimits::validFaceBytes(face.payloadByteLimit) ||
            !face.payloadBytes || face.payloadBytes>face.payloadByteLimit) return false;
        const auto& pbr=face.pbr; const auto& global=face.selection.volume.influences()[0];
        if(pbr.frame!=source.frame || !pbr.probesEnabled || pbr.class2CpuSky ||
            !emptyCpuCube(pbr.radiance) || !emptyCpuCube(pbr.irradiance) ||
            pbr.brdf.role!=SkyTextureRole::Environment || pbr.brdf.validate()!=SkyTextureCheck::Ready ||
            (mixed?!pbr.hasLegacyLightFunc():!pbr.legacyLightFunc.mips.empty()) ||
            pbr.inverseProjection!=terrainLightingInverseProjection(face.camera.projection) ||
            pbr.maxProbeLod!=static_cast<float>(config.radianceMipLevels()-1) ||
            pbr.radianceScale!=global.parameters[1] || pbr.irradianceScale!=global.parameters[0] ||
            pbr.defaultProbeRadius!=4096.f || pbr.defaultProbeRadius!=global.sphere[3] ||
            !std::equal(pbr.defaultProbeCenterEye.begin(),pbr.defaultProbeCenterEye.end(),global.sphere.begin()))
            return false;
        for(float value:pbr.environmentTransform) if(!std::isfinite(value)) return false;
        std::size_t total=0;
        if(environment)
        {
            if(!probeEnvironmentBatchValid(face.environment,face.camera) ||
                face.environment.skyPolicy.classicMode!=static_cast<int>(face.lighting.classicMode))return false;
            for(const auto& census:face.environment.census)total+=census.captured;
        }
        else if(!probeEnvironmentInputEmpty(face.environment))return false;
        for(unsigned index=0;index<face.batches.size();++index)
        {
            const auto& batch=face.batches[index];
            if(!batch.observed || batch.staticDraws>batch.drawn ||
                batch.riggedDraws!=batch.drawn-batch.staticDraws) return false;
            if(!batch.drawn)
            {
                if(batch.geometry.ready() || !batch.geometry.vertices().empty() || !batch.geometry.indices().empty() ||
                    !batch.geometry.draws().empty() || !batch.geometry.textures().empty() || !batch.view.matrices.empty())
                    return false;
                continue;
            }
            if(!batch.geometry.ready() || batch.geometry.identity().frame!=source.frame ||
                batch.geometry.mode()!=(index?PbrMeshMode::AlphaMask:PbrMeshMode::Opaque) ||
                batch.drawn!=batch.geometry.draws().size() || !batch.view.valid(batch.drawn) ||
                batch.view.width!=face.camera.extent.width || batch.view.height!=face.camera.extent.height)
                return false;
            const auto rigged=static_cast<std::size_t>(std::count_if(batch.geometry.draws().begin(),batch.geometry.draws().end(),
                [](const PbrMeshDraw& draw){return draw.skinned;}));
            if(rigged!=batch.riggedDraws) return false;
            total+=batch.drawn;
        }
        for(unsigned index=0;index<face.simpleBatches.size();++index)
        {
            const auto& batch=face.simpleBatches[index];
            if(!mixed)
            {
                if(batch.observed || batch.drawn || batch.staticDraws || batch.riggedDraws || batch.paletteSkips)
                    return false;
            }
            else if(!batch.observed || batch.staticDraws>batch.drawn ||
                batch.riggedDraws!=batch.drawn-batch.staticDraws)return false;
            if(!batch.drawn)
            {
                const auto& id=batch.geometry.identity();
                if(id.frame || id.epoch || id.resource || id.revision || batch.geometry.ready() ||
                    !batch.geometry.vertices().empty() || !batch.geometry.indices().empty() ||
                    !batch.geometry.draws().empty() || !batch.geometry.textures().empty() ||
                    batch.view.width || batch.view.height || !batch.view.matrices.empty() ||
                    batch.view.clear!=std::array<float,4>{})return false;
                continue;
            }
            if(!batch.geometry.ready() || batch.geometry.identity().frame!=source.frame ||
                batch.drawn!=batch.geometry.draws().size() || !batch.view.valid(batch.drawn) ||
                batch.view.width!=face.camera.extent.width || batch.view.height!=face.camera.extent.height)return false;
            const auto rigged=static_cast<std::size_t>(std::count_if(batch.geometry.draws().begin(),batch.geometry.draws().end(),
                [](const GrassDraw& draw){return draw.skinned;}));
            if(rigged!=batch.riggedDraws)return false;
            total+=batch.drawn;
        }
        {
            const auto& batch=face.legacyBatch;
            if(!materials)
            {
                if(batch.observed || batch.seenPasses || batch.drawn || batch.staticDraws || batch.riggedDraws ||
                    batch.paletteSkips)return false;
            }
            else if(!batch.observed || batch.seenPasses!=ProbeLegacyCapturedBatch::expectedPasses ||
                batch.staticDraws>batch.drawn || batch.riggedDraws!=batch.drawn-batch.staticDraws)return false;
            if(!batch.drawn)
            {
                const auto& id=batch.geometry.identity();
                if(id.frame || id.epoch || id.resource || id.revision || batch.geometry.ready() ||
                    !batch.geometry.vertices().empty() || !batch.geometry.indices().empty() ||
                    !batch.geometry.draws().empty() || !batch.geometry.textures().empty() ||
                    !batch.geometry.samplerTextureIndices().empty() || batch.view.width || batch.view.height ||
                    !batch.view.matrices.empty() || batch.view.clear!=std::array<float,4>{})return false;
            }
            else
            {
                if(!batch.geometry.ready() || batch.geometry.identity().frame!=source.frame ||
                    batch.drawn!=batch.geometry.draws().size() || !batch.view.valid(batch.drawn) ||
                    batch.view.width!=face.camera.extent.width || batch.view.height!=face.camera.extent.height ||
                    !probeLegacySourceOrder(batch.geometry.draws()))return false;
                const auto rigged=static_cast<std::size_t>(std::count_if(batch.geometry.draws().begin(),batch.geometry.draws().end(),
                    [](const LegacyMaterialDraw& draw){return draw.skinned;}));
                if(rigged!=batch.riggedDraws)return false;
                total+=batch.drawn;
            }
        }
        const GrassFrameView* materialView=nullptr;
        if(fullbright)
        {
            const auto clear=[&](const auto& batch) {
                if(!batch.geometry.ready())return true;
                if(environment && batch.view.clear!=std::array<float,4>{})return false;
                if(materialView && materialView->clear!=batch.view.clear)return false;
                if(!materialView)materialView=&batch.view;return true;
            };
            for(const auto& batch:face.batches)if(!clear(batch))return false;
            for(const auto& batch:face.simpleBatches)if(!clear(batch))return false;
            if(!clear(face.bumpBatch))return false;
            if(!clear(face.legacyBatch))return false;
        }
        for(unsigned index=0;index<face.fullbrightBatches.size();++index)
        {
            const auto& batch=face.fullbrightBatches[index];
            if(!fullbright)
            {
                if(batch.observed || batch.drawn || batch.staticDraws || batch.riggedDraws ||
                    batch.physicalDraws || batch.staticPhysical || batch.riggedPhysical || batch.seenPhases)return false;
            }
            else if(!batch.observed || batch.seenPhases!=ProbeFullbrightCapturedBatch::expectedPhases ||
                batch.staticDraws>batch.drawn || batch.riggedDraws!=batch.drawn-batch.staticDraws)return false;
            if(!batch.drawn)
            {
                if(batch.staticDraws || batch.riggedDraws || batch.physicalDraws || batch.staticPhysical ||
                    batch.riggedPhysical || !probeFullbrightSourceInputEmpty(batch.geometry,batch.view))return false;
                continue;
            }
            if(!probeFullbrightSourceGeometryValid(batch.geometry,batch.view,source.frame,face.camera.extent,index!=0) ||
                batch.drawn!=batch.geometry.draws().size() || !batch.physicalDraws || batch.physicalDraws>batch.drawn ||
                batch.staticPhysical>batch.physicalDraws || batch.riggedPhysical!=batch.physicalDraws-batch.staticPhysical ||
                batch.staticPhysical>batch.staticDraws || batch.riggedPhysical>batch.riggedDraws ||
                bool(batch.staticPhysical)!=bool(batch.staticDraws) || bool(batch.riggedPhysical)!=bool(batch.riggedDraws) ||
                batch.view.clear!=(materialView?materialView->clear:std::array<float,4>{}))return false;
            const auto rigged=static_cast<std::size_t>(std::count_if(batch.geometry.draws().begin(),batch.geometry.draws().end(),
                [](const FullbrightDraw& draw){return draw.skinned;}));
            if(rigged!=batch.riggedDraws)return false;
            total+=batch.drawn;
        }
        {
            const auto& batch=face.shinyBatch;
            if(!shiny && (batch.observed || batch.drawn || batch.staticDraws || batch.riggedDraws ||
                batch.physicalDraws || batch.staticPhysical || batch.riggedPhysical || batch.seenPhases))return false;
            if(shiny && (!batch.observed || batch.seenPhases!=ProbeShinyCapturedBatch::expectedPhases ||
                batch.staticDraws>batch.drawn || batch.riggedDraws!=batch.drawn-batch.staticDraws))return false;
            if(!batch.drawn)
            {
                if(batch.staticDraws || batch.riggedDraws || batch.physicalDraws || batch.staticPhysical ||
                    batch.riggedPhysical || batch.environmentTransform!=std::array<float,9>{} ||
                    !probeShinySourceInputEmpty(batch.geometry,batch.view))return false;
            }
            else
            {
                if(!probeShinySourceGeometryValid(batch.geometry,batch.view,source.frame,face.camera.extent) ||
                    batch.drawn!=batch.geometry.geometry().draws().size() || !batch.physicalDraws ||
                    batch.physicalDraws>batch.drawn || batch.staticPhysical>batch.physicalDraws ||
                    batch.riggedPhysical!=batch.physicalDraws-batch.staticPhysical ||
                    batch.staticPhysical>batch.staticDraws || batch.riggedPhysical>batch.riggedDraws ||
                    bool(batch.staticPhysical)!=bool(batch.staticDraws) || bool(batch.riggedPhysical)!=bool(batch.riggedDraws) ||
                    batch.environmentTransform!=pbr.environmentTransform ||
                    batch.view.clear!=(materialView?materialView->clear:std::array<float,4>{}))return false;
                const auto& draws=batch.geometry.geometry().draws();
                const auto rigged=static_cast<std::size_t>(std::count_if(draws.begin(),draws.end(),
                    [](const GrassDraw& draw){return draw.skinned;}));
                if(rigged!=batch.riggedDraws)return false;
                total+=batch.drawn;
            }
        }
        const auto phaseBatch=[&](const auto& batch,auto validate,auto empty) {
            using Batch=std::decay_t<decltype(batch)>;
            if(!bump && (batch.observed || batch.drawn || batch.staticDraws || batch.riggedDraws || batch.seenPhases))return false;
            if(bump && (!batch.observed || batch.seenPhases!=Batch::expectedPhases ||
                batch.staticDraws>batch.drawn || batch.riggedDraws!=batch.drawn-batch.staticDraws))return false;
            if(!batch.drawn)return !batch.staticDraws && !batch.riggedDraws && empty(batch.geometry,batch.view);
            if(!validate(batch.geometry,batch.view,source.frame,face.camera.extent) ||
                batch.drawn!=batch.geometry.draws().size() ||
                batch.view.clear!=(materialView?materialView->clear:std::array<float,4>{}))return false;
            const auto rigged=static_cast<std::size_t>(std::count_if(batch.geometry.draws().begin(),batch.geometry.draws().end(),
                [](const auto& draw){return draw.skinned;}));
            if(rigged!=batch.riggedDraws)return false;
            total+=batch.drawn;return true;
        };
        if(!phaseBatch(face.bumpBatch,probeBumpSourceGeometryValid,probeBumpSourceInputEmpty) ||
            !phaseBatch(face.postBumpBatch,probePostBumpSourceGeometryValid,probePostBumpSourceInputEmpty))return false;
        // A sealed collector owns this charge, but the transport API also
        // accepts public value copies. Recompute before copying payloads so a
        // changed byte count cannot bypass the collector's aggregate bound.
        std::size_t payload=0;
        SharedMipChargeTracker faceTracker;
        const auto add=[&](std::size_t count,std::size_t stride=1) {
            if(!stride || payload>face.payloadByteLimit ||
                count>(face.payloadByteLimit-payload)/stride)return false;
            payload+=count*stride;return true;
        };
        for(const auto& batch:face.batches)
        {
            if(!batch.drawn)continue;
            if(!add(batch.geometry.vertices().size(),sizeof(PbrMeshVertex)) ||
                !add(batch.geometry.indices().size(),sizeof(std::uint32_t)) ||
                !add(batch.geometry.draws().size(),sizeof(PbrMeshDraw)))return false;
            for(const auto& texture:batch.geometry.textures())for(const auto& mip:texture.mips)
                if(!faceTracker.charge(mip.bytes,add))return false;
            for(const auto& matrix:batch.view.matrices)
                if(!add(1,sizeof(matrix)) || !add(matrix.skin.joints.size(),sizeof(std::array<float,12>)))return false;
        }
        for(const auto& batch:face.simpleBatches)
        {
            std::size_t bytes=0;
            if(!probeSourceGeometryPayload(batch.geometry,batch.view,bytes,face.payloadByteLimit,&faceTracker) || !add(bytes))return false;
        }
        std::size_t legacyBytes=0;
        if(!probeSourceLegacyPayload(face.legacyBatch.geometry,face.legacyBatch.view,legacyBytes,face.payloadByteLimit,&faceTracker) || !add(legacyBytes))return false;
        for(const auto& batch:face.fullbrightBatches)
        {
            std::size_t bytes=0;
            if(!probeSourceFullbrightPayload(batch.geometry,batch.view,bytes,face.payloadByteLimit,&faceTracker) || !add(bytes))return false;
        }
        std::size_t shinyBytes=0;
        if(!probeSourceShinyPayload(face.shinyBatch.geometry,face.shinyBatch.view,shinyBytes,face.payloadByteLimit,&faceTracker) || !add(shinyBytes))return false;
        std::size_t bumpBytes=0,postBytes=0;
        if(!probeSourceLegacyPayload(face.bumpBatch.geometry,face.bumpBatch.view,bumpBytes,face.payloadByteLimit,&faceTracker) || !add(bumpBytes) ||
            !probeSourcePostBumpPayload(face.postBumpBatch.geometry,face.postBumpBatch.view,postBytes,face.payloadByteLimit,&faceTracker) || !add(postBytes))return false;
        std::size_t environmentBytes=0;
        if(!probeEnvironmentPayload(face.environment,environmentBytes,face.payloadByteLimit,&faceTracker) || !add(environmentBytes))return false;
        for(const auto& mip:pbr.brdf.mips)if(!faceTracker.charge(mip.bytes,add))return false;
        for(const auto& mip:pbr.legacyLightFunc.mips)if(!faceTracker.charge(mip.bytes,add))return false;
        return total!=0 && payload==face.payloadBytes;
    }
    const Entry* findSerial(Id serial) const
    {
        for(const auto& entry:mEntries) if(entry.source.sourceSerial==serial) return &entry;
        return nullptr;
    }
public:
    NativeProbePublicationRegistry()=default;
    NativeProbePublicationRegistry(const NativeProbePublicationRegistry&)=delete;
    NativeProbePublicationRegistry& operator=(const NativeProbePublicationRegistry&)=delete;
    // Admission shares the exact registry metadata/census contract without
    // allocating a device or assuming native dependency publications exist.
    static bool validateCaptureMetadata(const ProbePbrCapturedFace& face,Id managerEpoch)
    {
        if(!validId(managerEpoch))return false;
        NativeProbePublicationRegistry validation;
        validation.mManagerEpoch=managerEpoch;
        return validation.validCapture(face);
    }
    static bool validateDefaultCaptureMetadata(const ProbeDefaultCapturedFace& face,Id managerEpoch)
    {
        return validId(managerEpoch) && face.source.identity.managerEpoch==managerEpoch &&
            validateProbeDefaultCapturedFace(face);
    }
    bool ready() const { return mDevice && mQueue && validId(mBackend) && validId(mProvider) && validId(mManagerEpoch) && validId(mCompletedPolicyRevision); }
    bool matchesScope(ID3D12Device* device,ID3D12CommandQueue* queue,
        Id backend,Id provider,Id managerEpoch) const
    {
        return ready() && backend==mBackend && provider==mProvider && managerEpoch==mManagerEpoch &&
            sameD3D12Device(device,mDevice.Get()) && identity(queue)==mQueueIdentity;
    }
    std::size_t size() const { return mEntries.size(); }
    std::size_t bootstrapSize() const
    {return static_cast<std::size_t>(std::count_if(mEntries.begin(),mEntries.end(),[](const Entry& value){return !value.sourceBootstrap.empty();}));}
    std::size_t completeSize() const {return size()-bootstrapSize();}
    NativeProbeDependencyState dependencyState(const ProbeSourceIdentity& source) const
    {
        if(!ready() || !source.valid() || source.managerEpoch!=mManagerEpoch)return NativeProbeDependencyState::Stale;
        for(const auto& entry:mEntries)
        {
            if(entry.source.sourceSerial==source.sourceSerial)
                return entry.source!=source?NativeProbeDependencyState::Stale:
                    (entry.sourceBootstrap.empty()?NativeProbeDependencyState::Complete:NativeProbeDependencyState::Bootstrap);
            if(entry.source.cubeIndex==source.cubeIndex)return NativeProbeDependencyState::Stale;
        }
        return NativeProbeDependencyState::Missing;
    }
    Id managerEpoch() const { return mManagerEpoch; }
    Id completedPolicyRevision() const {return ready()?mCompletedPolicyRevision:0;}
    void clear()
    {
        if(!mEntries.empty())mCompletedPolicyRevision=nextProbeSourceVersion();
        mEntries.clear();
    }

    NativeProbeRegistryCheck reset(ID3D12Device* device,ID3D12CommandQueue* queue,
        Id backend,Id provider,Id managerEpoch,std::string* diagnostic=nullptr)
    {
        if(!device || !queue || queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            !validId(backend) || !validId(provider) || !validId(managerEpoch))
            return result(NativeProbeRegistryCheck::InvalidScope,"registry-scope",diagnostic);
        Com<ID3D12Device> queueDevice;
        const Id queueIdentity=identity(queue);
        if(!queueIdentity || FAILED(queue->GetDevice(IID_PPV_ARGS(&queueDevice))) ||
            !sameD3D12Device(device,queueDevice.Get()))
            return result(NativeProbeRegistryCheck::InvalidScope,"registry-queue-device",diagnostic);
        const Id revision=nextProbeSourceVersion();
        if(!validId(revision))return result(NativeProbeRegistryCheck::InvalidScope,"registry-policy-revision-exhausted",diagnostic);
        mEntries.clear(); mDevice=device; mQueue=queue;mCompletedPolicyRevision=revision;
        mBackend=backend; mProvider=provider; mManagerEpoch=managerEpoch; mQueueIdentity=queueIdentity;
        return result(NativeProbeRegistryCheck::Ready,"ready",diagnostic);
    }

    NativeProbeRegistryCheck erase(const ProbeSourceIdentity& source,std::string* diagnostic=nullptr)
    {
        if(!ready()) return result(NativeProbeRegistryCheck::InvalidScope,"registry-not-configured",diagnostic);
        if(!source.valid() || source.managerEpoch!=mManagerEpoch)
            return result(NativeProbeRegistryCheck::InvalidSource,"registry-erase-source-scope",diagnostic);
        for(auto entry=mEntries.begin();entry!=mEntries.end();++entry)
            if(entry->source.sourceSerial==source.sourceSerial)
            {
                if(entry->source!=source) return result(NativeProbeRegistryCheck::InvalidSource,"registry-erase-stale-source",diagnostic);
                const Id revision=nextProbeSourceVersion();
                if(!validId(revision))return result(NativeProbeRegistryCheck::InvalidScope,"registry-policy-revision-exhausted",diagnostic);
                mEntries.erase(entry);mCompletedPolicyRevision=revision;
                return result(NativeProbeRegistryCheck::Ready,"ready",diagnostic);
            }
        return result(NativeProbeRegistryCheck::NotReady,"registry-source-missing",diagnostic);
    }

    NativeProbeRegistryCheck installBootstrap(const ProbeSourceIdentity& source,const ReflectionProbeUpdateConfig& config,
        const ReflectionProbeNativeSourceBootstrap& bootstrap,std::string* diagnostic=nullptr)
    {
        if(!ready())return result(NativeProbeRegistryCheck::InvalidScope,"registry-not-configured",diagnostic);
        if(!validBootstrap(source,config,bootstrap))
            return result(NativeProbeRegistryCheck::InvalidSource,"registry-neutral-bootstrap-scope",diagnostic);
        for(const auto& entry:mEntries)
        {
            if(entry.source.sourceSerial==source.sourceSerial)
            {
                if(entry.source!=source || !reflectionProbeSourceStorageCompatible(config,entry.config))
                    return result(NativeProbeRegistryCheck::InvalidSource,"registry-bootstrap-source-remap",diagnostic);
                const auto& rad=entry.sourceBootstrap.empty()?entry.publication.radiance:entry.sourceBootstrap.radiance();
                if(rad.srv().Format!=bootstrap.radiance().srv().Format)
                    return result(NativeProbeRegistryCheck::Incompatible,"registry-bootstrap-packed-format",diagnostic);
                // Never downgrade a complete scene or swap an already admitted
                // neutral pair while other source lists retain that pair.
                return result(NativeProbeRegistryCheck::Ready,"ready",diagnostic);
            }
            if(entry.source.cubeIndex==source.cubeIndex || entry.source.sourceSerial==bootstrap.identity().defaultProbe)
                return result(NativeProbeRegistryCheck::Duplicate,"registry-bootstrap-slot-or-neutral-identity",diagnostic);
        }
        if(mEntries.size()>=WaterProbeVolumeSnapshot::maxInfluences)
            return result(NativeProbeRegistryCheck::Limit,"registry-source-limit",diagnostic);
        Entry next;next.source=source;next.config=config;next.sourceBootstrap=bootstrap;
        mEntries.push_back(std::move(next));return result(NativeProbeRegistryCheck::Ready,"ready",diagnostic);
    }
    NativeProbeRegistryCheck installBootstraps(const std::vector<ProbeSourceIdentity>& sources,
        const ReflectionProbeUpdateConfig& config,const ReflectionProbeNativeSourceBootstrap& bootstrap,
        std::string* diagnostic=nullptr)
    {
        if(sources.empty() || sources.size()>WaterProbeVolumeSnapshot::maxInfluences)
            return result(NativeProbeRegistryCheck::Limit,"registry-bootstrap-row-limit",diagnostic);
        // Validate and allocate on a copy so one bad/stale selected row cannot
        // leave a partially installed neutral dependency set.
        NativeProbePublicationRegistry pending;
        pending.mDevice=mDevice;pending.mQueue=mQueue;pending.mBackend=mBackend;pending.mProvider=mProvider;
        pending.mManagerEpoch=mManagerEpoch;pending.mQueueIdentity=mQueueIdentity;pending.mEntries=mEntries;
        pending.mCompletedPolicyRevision=mCompletedPolicyRevision;
        for(std::size_t index=0;index<sources.size();++index)
        {
            for(std::size_t prior=0;prior<index;++prior)
                if(sources[prior].sourceSerial==sources[index].sourceSerial || sources[prior].cubeIndex==sources[index].cubeIndex)
                    return result(NativeProbeRegistryCheck::Duplicate,"registry-bootstrap-duplicate-row",diagnostic);
            const auto checked=pending.installBootstrap(sources[index],config,bootstrap,diagnostic);
            if(checked!=NativeProbeRegistryCheck::Ready)return checked;
        }
        mEntries.swap(pending.mEntries);return result(NativeProbeRegistryCheck::Ready,"ready",diagnostic);
    }

    NativeProbeRegistryCheck publish(const ProbeSourceIdentity& source,const ReflectionProbeUpdateIdentity& producer,
        const ReflectionProbeUpdateConfig& config,const ReflectionProbeNativeGeneration& publication,
        std::string* diagnostic=nullptr)
    {
        if(!ready()) return result(NativeProbeRegistryCheck::InvalidScope,"registry-not-configured",diagnostic);
        if(!producerMatches(producer,source))
            return result(NativeProbeRegistryCheck::InvalidSource,"registry-source-producer-scope",diagnostic);
        if(!validPublication(source,producer,config,publication))
            return result(NativeProbeRegistryCheck::InvalidPublication,"registry-complete-publication",diagnostic);
        std::size_t replace=mEntries.size();
        const Id rad=identity(publication.radiance.resource()),irr=identity(publication.irradiance.resource());
        for(std::size_t index=0;index<mEntries.size();++index)
        {
            const auto& entry=mEntries[index];
            if(entry.source.sourceSerial==source.sourceSerial)
            {
                if(entry.source!=source || (entry.sourceBootstrap.empty()?
                    (!(entry.producer==producer) || !(entry.config==config)):
                    (!reflectionProbeSourceStorageCompatible(config,entry.config) ||
                        entry.sourceBootstrap.radiance().srv().Format!=publication.radiance.srv().Format)))
                    return result(NativeProbeRegistryCheck::InvalidSource,"registry-source-remap-requires-erase",diagnostic);
                if(entry.sourceBootstrap.empty() && publication.witness->generation<=entry.publication.witness->generation)
                    return result(NativeProbeRegistryCheck::StaleGeneration,"registry-publication-generation",diagnostic);
                replace=index; continue;
            }
            if(!entry.sourceBootstrap.empty() && entry.sourceBootstrap.identity().defaultProbe==producer.defaultProbe)
                return result(NativeProbeRegistryCheck::InvalidSource,"registry-neutral-identity-is-not-source",diagnostic);
            if(entry.source.cubeIndex==source.cubeIndex || entry.producer.defaultProbe==producer.defaultProbe ||
                entry.producer.fence==producer.fence)
                return result(NativeProbeRegistryCheck::Duplicate,"registry-source-slot-or-producer-alias",diagnostic);
            for(auto* resource:{entry.publication.radiance.resource(),entry.publication.irradiance.resource()})
                if(identity(resource)==rad || identity(resource)==irr)
                    return result(NativeProbeRegistryCheck::AliasedResource,"registry-publication-resource-alias",diagnostic);
            if(!entry.sourceBootstrap.empty())for(auto* resource:{entry.sourceBootstrap.radiance().resource(),entry.sourceBootstrap.irradiance().resource()})
                if(identity(resource)==rad || identity(resource)==irr)
                    return result(NativeProbeRegistryCheck::AliasedResource,"registry-publication-neutral-resource-alias",diagnostic);
        }
        if(replace==mEntries.size() && mEntries.size()>=WaterProbeVolumeSnapshot::maxInfluences)
            return result(NativeProbeRegistryCheck::Limit,"registry-source-limit",diagnostic);
        // Freeze caller-visible witness metadata; only immutable producer
        // artifacts and their native leases remain shared with the caller.
        Entry next; next.source=source; next.producer=producer; next.config=config;
        next.publication=publication;
        next.publication.witness=std::make_shared<const ReflectionProbePublishedGeneration>(*publication.witness);
        const Id revision=nextProbeSourceVersion();
        if(!validId(revision))return result(NativeProbeRegistryCheck::InvalidScope,"registry-policy-revision-exhausted",diagnostic);
        if(replace<mEntries.size()) mEntries[replace]=std::move(next);
        else mEntries.push_back(std::move(next));
        mCompletedPolicyRevision=revision;
        return result(NativeProbeRegistryCheck::Ready,"ready",diagnostic);
    }

private:
    template<class Capture> NativeProbeRegistryCheck resolveRows(const Capture& face,const ProbeSourceIdentity& updatingSource,
        const ReflectionProbeUpdateIdentity& updatingProducer,Id generation,
        const ReflectionProbeGpuSourceInputs& callbackInputs,NativeProbeSourceResolution& output,
        std::string* diagnostic=nullptr) const
    {
        output={};
        if(!ready()) return result(NativeProbeRegistryCheck::InvalidScope,"registry-not-configured",diagnostic);
        if(updatingSource!=face.source.identity || !producerMatches(updatingProducer,updatingSource))
            return result(NativeProbeRegistryCheck::InvalidSource,"registry-updating-source-scope",diagnostic);
        if(!validId(generation) || !callbackInputs.matchesDevice(mDevice.Get()) ||
            !callbackInputs.matchesIdentity(updatingProducer))
            return result(NativeProbeRegistryCheck::InvalidCallback,"registry-updating-native-pair",diagnostic);
        const auto& prior=callbackInputs.radiance.info();
        const bool direct=face.source.phase==ReflectionProbeSourcePhase::Direct;
        const float radianceScale=(direct?.5f:1.f)*face.source.resetFade;
        const float irradianceScale=direct?0.f:face.source.resetFade;
        if(prior.generation>=generation || prior.extent.width!=face.config.resolution ||
            prior.extent.height!=face.config.resolution || prior.mipLevels!=face.config.radianceMipLevels() ||
            callbackInputs.radianceScale!=radianceScale || callbackInputs.irradianceScale!=irradianceScale ||
            (direct && !callbackInputs.irradiance.empty() &&
                callbackInputs.irradiance.info().generation!=prior.generation) ||
            (!direct && (callbackInputs.irradiance.empty() ||
                callbackInputs.irradiance.info().generation!=generation)))
            return result(NativeProbeRegistryCheck::InvalidCallback,"registry-source-phase-generation-scales",diagnostic);
        if(static_cast<std::uint32_t>(updatingSource.cubeIndex)>=face.spatial.volume().arrayCubes())
            return result(NativeProbeRegistryCheck::InvalidCapture,"registry-updating-cube-domain",diagnostic);
        NativeProbeSourceResolution next;
        next.source=updatingSource; next.producerIdentity=updatingProducer;
        next.config=face.config; next.generation=generation; next.volume=face.spatial;
        next.updating=callbackInputs; next.device=mDevice; next.queue=mQueue;
        next.sources.reserve(face.spatial.cubeIndices().size()); next.elements.reserve(face.spatial.cubeIndices().size());
        std::vector<std::pair<Id,ReflectionProbeNativeSourceBootstrap>> resources;
        bool foundUpdating=false;
        const auto format=callbackInputs.radiance.srv().Format;
        // The current producer remains authoritative even when the stock UBO
        // omits its incomplete/occluded row. Omitting that row cannot bypass
        // source-version, cube assignment or prior native-pair validation.
        const Entry* updatingEntry=findSerial(updatingSource.sourceSerial);
        for(const auto& entry:mEntries)
            if(entry.source.cubeIndex==updatingSource.cubeIndex && entry.source!=updatingSource)
                return result(NativeProbeRegistryCheck::InvalidSource,"registry-updating-slot-assignment-changed",diagnostic);
        if(updatingEntry && updatingEntry->source!=updatingSource)
            return result(NativeProbeRegistryCheck::InvalidSource,"registry-updating-source-version-changed",diagnostic);
        if(updatingEntry && updatingEntry->sourceBootstrap.empty())
        {
            if(!(updatingEntry->producer==updatingProducer) || !(updatingEntry->config==face.config) ||
                !validPublication(updatingEntry->source,updatingEntry->producer,updatingEntry->config,updatingEntry->publication) ||
                !updatingEntry->publication.radiance.matches(callbackInputs.radiance.artifact()) ||
                (direct && !updatingEntry->publication.irradiance.matches(callbackInputs.irradiance.artifact())))
                return result(NativeProbeRegistryCheck::InvalidCallback,"registry-prior-complete-pair-mismatch",diagnostic);
        }
        else if(prior.kind!=ReflectionProbeArtifactKind::ClearedRadiance || prior.generation)
            return result(NativeProbeRegistryCheck::NotReady,"registry-prior-publication-missing",diagnostic);
        else if(updatingEntry && (!validBootstrap(updatingEntry->source,face.config,updatingEntry->sourceBootstrap) ||
            updatingEntry->sourceBootstrap.radiance().srv().Format!=format))
            return result(NativeProbeRegistryCheck::InvalidSource,"registry-updating-bootstrap-scope",diagnostic);
        for(std::uint32_t cube:face.spatial.cubeIndices())
        {
            const ProbeSourceIdentity* source=nullptr;
            for(const auto& row:face.selection.rows) if(row.cubeIndex==static_cast<std::int32_t>(cube))
            {
                if(source) return result(NativeProbeRegistryCheck::Duplicate,"registry-capture-duplicate-cube",diagnostic);
                source=&row;
            }
            if(!source) return result(NativeProbeRegistryCheck::InvalidCapture,"registry-capture-cube-row-missing",diagnostic);
            for(const auto& registered:mEntries)
                if(registered.source.cubeIndex==static_cast<std::int32_t>(cube) && registered.source!=*source)
                    return result(NativeProbeRegistryCheck::InvalidSource,"registry-selected-slot-assignment-changed",diagnostic);
            const Entry* entry=findSerial(source->sourceSerial);
            if(entry && entry->source!=*source)
                return result(NativeProbeRegistryCheck::InvalidSource,"registry-selected-source-version-changed",diagnostic);
            NativeSpatialProbeElement element; element.cubeIndex=cube;
            const ReflectionProbeNativeCube* rad=nullptr; const ReflectionProbeNativeCube* irr=nullptr;
            if(*source==updatingSource)
            {
                if(foundUpdating) return result(NativeProbeRegistryCheck::Duplicate,"registry-updating-source-duplicate",diagnostic);
                foundUpdating=true; element.expectedIdentity=updatingProducer;
                if(updatingEntry && updatingEntry->sourceBootstrap.empty())
                    element.publication=updatingEntry->publication;
                rad=&callbackInputs.radiance; irr=&callbackInputs.irradiance;
            }
            else
            {
                if(!entry) return result(NativeProbeRegistryCheck::NotReady,"registry-selected-publication-missing",diagnostic);
                if(!reflectionProbeSourceStorageCompatible(face.config,entry->config))
                    return result(NativeProbeRegistryCheck::Incompatible,"registry-publication-storage-profile",diagnostic);
                if(!entry->sourceBootstrap.empty())
                {
                    if(!validBootstrap(entry->source,entry->config,entry->sourceBootstrap))
                        return result(NativeProbeRegistryCheck::InvalidSource,"registry-selected-bootstrap",diagnostic);
                    element.sourceBootstrap=entry->sourceBootstrap;
                    rad=&element.sourceBootstrap.radiance();irr=&element.sourceBootstrap.irradiance();
                }
                else
                {
                    if(!validPublication(entry->source,entry->producer,entry->config,entry->publication))
                        return result(NativeProbeRegistryCheck::InvalidPublication,"registry-selected-publication",diagnostic);
                    element.expectedIdentity=entry->producer; element.publication=entry->publication;
                    rad=&element.publication.radiance; irr=&element.publication.irradiance;
                }
            }
            if(rad->srv().Format!=format || (!irr->empty() && irr->srv().Format!=format))
                return result(NativeProbeRegistryCheck::Incompatible,"registry-publication-packed-format",diagnostic);
            for(const auto* lease:{rad,irr}) if(!lease->empty())
            {
                const Id resource=identity(lease->resource());
                for(const auto& previous:resources)if(resource==previous.first &&
                    (element.sourceBootstrap.empty() || previous.second.empty() || !element.sourceBootstrap.same(previous.second)))
                    return result(NativeProbeRegistryCheck::AliasedResource,"registry-selected-resource-alias",diagnostic);
                resources.emplace_back(resource,element.sourceBootstrap);
            }
            next.sources.push_back(*source); next.elements.push_back(std::move(element));
        }
        // The stock source UBO can omit the updating probe (for example,
        // until its first GL cycle is complete). Keep exactly those sampled
        // rows and retain an unsampled prior certificate separately so packet
        // revalidation cannot lose the authoritative own-source history.
        if(!foundUpdating && updatingEntry && updatingEntry->sourceBootstrap.empty())
            next.updatingPublication=updatingEntry->publication;
        // This resolves the captured immutable scope. A live caller must still
        // revalidate manager selection before a new consumer submission; erasing
        // registry entries never revokes independently retained in-flight leases.
        output=std::move(next);
        return result(NativeProbeRegistryCheck::Ready,"ready",diagnostic);
    }
public:
    NativeProbeRegistryCheck resolveOrdinary(const ProbeOrdinarySelectionObservation& selection,
        NativeProbeOrdinaryResolution& output,std::string* diagnostic=nullptr) const
    {
        output={};
        if(!ready())return result(NativeProbeRegistryCheck::InvalidScope,"registry-not-configured",diagnostic);
        if(!selection.valid() || selection.managerEpoch!=mManagerEpoch)
            return result(NativeProbeRegistryCheck::InvalidCapture,"registry-ordinary-selection",diagnostic);
        NativeProbeOrdinaryResolution next;
        next.selection=selection; next.device=mDevice; next.queue=mQueue;
        next.elements.reserve(selection.spatial.cubeIndices().size());
        ReflectionProbeUpdateConfig defaults;
        DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
        std::vector<Id> resources; resources.reserve(selection.spatial.cubeIndices().size()*2);
        for(std::uint32_t cube:selection.spatial.cubeIndices())
        {
            const ProbeSourceIdentity* source=nullptr;
            for(const auto& row:selection.rows)if(row.cubeIndex==static_cast<std::int32_t>(cube))source=&row;
            if(!source)return result(NativeProbeRegistryCheck::InvalidCapture,"registry-ordinary-cube-row",diagnostic);
            for(const auto& entry:mEntries)
                if(entry.source.cubeIndex==static_cast<std::int32_t>(cube) && entry.source!=*source)
                    return result(NativeProbeRegistryCheck::InvalidSource,"registry-ordinary-slot-assignment-changed",diagnostic);
            const Entry* entry=findSerial(source->sourceSerial);
            if(!entry)return result(NativeProbeRegistryCheck::NotReady,"registry-ordinary-publication-missing",diagnostic);
            if(entry->source!=*source)
                return result(NativeProbeRegistryCheck::InvalidSource,"registry-ordinary-source-version-changed",diagnostic);
            if(!entry->sourceBootstrap.empty())
                return result(NativeProbeRegistryCheck::NotReady,"registry-ordinary-bootstrap-not-complete",diagnostic);
            if(!validPublication(entry->source,entry->producer,entry->config,entry->publication))
                return result(NativeProbeRegistryCheck::InvalidPublication,"registry-ordinary-complete-publication",diagnostic);
            if(cube==0)defaults=entry->config;
            if(!probeOrdinaryMixedPublicationProfile(defaults,entry->config,cube) ||
                entry->config.probeLevel!=selection.spatial.probeLevel())
                return result(NativeProbeRegistryCheck::Incompatible,"registry-ordinary-mixed-profile",diagnostic);
            const auto currentFormat=entry->publication.radiance.srv().Format;
            if(format!=DXGI_FORMAT_UNKNOWN && currentFormat!=format)
                return result(NativeProbeRegistryCheck::Incompatible,"registry-ordinary-packed-format",diagnostic);
            format=currentFormat;
            for(const auto* lease:{&entry->publication.radiance,&entry->publication.irradiance})
            {
                const Id resource=identity(lease->resource());
                if(!resource || std::find(resources.begin(),resources.end(),resource)!=resources.end())
                    return result(NativeProbeRegistryCheck::AliasedResource,"registry-ordinary-resource-alias",diagnostic);
                resources.push_back(resource);
            }
            NativeSpatialProbeElement element;
            element.cubeIndex=cube; element.expectedIdentity=entry->producer; element.publication=entry->publication;
            element.publication.witness=std::make_shared<const ReflectionProbePublishedGeneration>(*entry->publication.witness);
            next.elements.push_back(std::move(element));
        }
        // Admission freezes this exact selection only. A live caller must
        // recheck manager/frame/selection before a fresh consumer submission.
        auto origin=std::make_shared<NativeProbeOrdinaryResolution::Origin>();
        origin->selection=next.selection;origin->elements=next.elements;
        origin->device=next.device;origin->queue=next.queue;next.mOrigin=std::move(origin);
        if(!next.ready())return result(NativeProbeRegistryCheck::InvalidPublication,"registry-ordinary-resolution",diagnostic);
        output=std::move(next);
        return result(NativeProbeRegistryCheck::Ready,"ready",diagnostic);
    }

    NativeProbeRegistryCheck resolve(const ProbePbrCapturedFace& face,const ProbeSourceIdentity& updatingSource,
        const ReflectionProbeUpdateIdentity& updatingProducer,Id generation,
        const ReflectionProbeGpuSourceInputs& callbackInputs,NativeProbeSourceResolution& output,
        std::string* diagnostic=nullptr) const
    {
        output={};
        if(!ready())return result(NativeProbeRegistryCheck::InvalidScope,"registry-not-configured",diagnostic);
        if(!validCapture(face))return result(NativeProbeRegistryCheck::InvalidCapture,"registry-captured-face",diagnostic);
        return resolveRows(face,updatingSource,updatingProducer,generation,callbackInputs,output,diagnostic);
    }
    NativeProbeRegistryCheck resolveDefault(const ProbeDefaultCapturedFace& face,const ProbeSourceIdentity& updatingSource,
        const ReflectionProbeUpdateIdentity& updatingProducer,Id generation,
        const ReflectionProbeGpuSourceInputs& callbackInputs,NativeProbeSourceResolution& output,
        std::string* diagnostic=nullptr) const
    {
        output={};
        if(!ready())return result(NativeProbeRegistryCheck::InvalidScope,"registry-not-configured",diagnostic);
        if(!validateDefaultCaptureMetadata(face,mManagerEpoch))
            return result(NativeProbeRegistryCheck::InvalidCapture,"registry-default-captured-face",diagnostic);
        if(!(face.scene.identity==updatingProducer) || face.scene.generation!=generation)
            return result(NativeProbeRegistryCheck::InvalidCapture,"registry-default-producer-generation",diagnostic);
        return resolveRows(face,updatingSource,updatingProducer,generation,callbackInputs,output,diagnostic);
    }
};
}
