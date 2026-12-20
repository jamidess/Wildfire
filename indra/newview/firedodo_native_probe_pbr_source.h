// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// A bounded native PBR contribution to a local/manual probe source face.
#pragma once

#include "firedodo_native_probe_pbr_geometry.h"
#include "firedodo_native_probe_fullbright_scene.h"
#include "firedodo_native_probe_fullbright_shiny_scene.h"
#include "firedodo_native_probe_post_bump_scene.h"
#include "firedodo_native_probe_environment_sky.h"
#include "firedodo_native_probe_pbr_capture.h"
#include "firedodo_native_probe_source_spatial_resources.h"
#include "firedodo_native_reflection_probe_source_scene.h"
#include "firedodo_native_lighting_projection.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace firedodo_native
{
// Original source-eye geometry/materials and observed lighting/selector data.
// This packet does not certify complete viewer-scene coverage. A caller using
// this draw as its entire face defines and certifies that bounded scene.
// Sky/terrain/vegetation require the explicit environment domain; blended
// alpha, water, arbitrary extensions and live replay are not implied.
struct ProbePbrSourcePacket
{
    ReflectionProbeUpdateIdentity producerIdentity;
    Id generation=0;
    ReflectionProbeUpdateConfig config;
    ReflectionProbeFaceObservation observation;
    SpatialProbeVolumeSnapshot volume;
    std::vector<NativeSpatialProbeElement> bank;
    std::uint32_t updatingCube=0;
    // Absent-only authoritative prior pair; never added to the sampled bank.
    ReflectionProbeNativeGeneration updatingPublication;
    PbrMeshSnapshot geometry;
    GrassFrameView view;
    TerrainLightingParameters lighting;
    TerrainPbrLightingSnapshot pbr;
    // Empty selects the legacy geometry/view above. Populated selects ordered
    // admitted material families and requires both legacy fields to be empty.
    // The geometry owner draws all batches before one source lighting pass.
    std::vector<ProbePbrGeometryBatch> batches;
    // The explicit bounded opaque source domain adds SIMPLE in stock pool
    // order, with one observed opaque slot and one observed mask slot.
    std::vector<ProbeSimpleGeometryBatch> simpleBatches;
    ProbeLegacyGeometryBatch legacyBatch;
    std::vector<ProbeFullbrightSceneBatch> fullbrightBatches;
    ProbeFullbrightShinySceneBatch shinyBatch;
    ProbeBumpGeometryBatch bumpBatch;
    ProbePostBumpSceneBatch postBumpBatch;
    ProbeEnvironmentBatch environment;
    // Required for typed neutral dependency rows; older complete-only packets
    // retain their existing default-zero scope and admission behavior.
    Id sourceManagerEpoch=0;
};

// Records geometry, phase-aware native spatial feedback, original PBR source
// lighting and the native-to-cube row conversion on the producer's own list.
// The supplied HDR target is replaced by this bounded PBR result; it is not a
// blend adapter for a partially assembled face. No queue submission, fence
// signaling, GPU wait, GL image import or final display processing occurs here.
// The producer retains this callback and all its dependencies through actual
// retirement, including cancellation and failures after recording begins.
class ProbePbrSourceDraw final:public ReflectionProbeNativeSourceDraw
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Device> mDevice;
    Com<ID3D12CommandQueue> mQueue;
    Com<IUnknown> mDeviceIdentity;
    std::shared_ptr<const ProbePbrSourcePacket> mPacket;
    std::shared_ptr<NativeSourceSpatialProbeResources> mFeedback;
    std::shared_ptr<const NativeSpatialProbeBinding> mBinding;
    ProbePbrGeometryFrame mGeometry;
    TerrainLightingDiagnosticFrame mLighting;
    ProbeFullbrightSceneFrame mFullbright;
    ProbeFullbrightShinySceneFrame mShiny;
    ProbeBumpPostSceneFrame mBumpPost;
    ProbeEnvironmentSkyFrame mSky;
    reflection_probe_source_detail::Copies mCopies;
    std::string mDiagnostics;
    bool mCreateAttempted=false,mCreated=false,mAttempted=false,mRecorded=false;

    static Id identity(IUnknown* object)
    {
        Com<IUnknown> value;
        return object && SUCCEEDED(object->QueryInterface(IID_PPV_ARGS(&value)))?
            static_cast<Id>(reinterpret_cast<std::uintptr_t>(value.Get())):0;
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
        const Id fields[]{value.backend,value.provider,value.epoch,value.defaultProbe,value.queue,value.fence};
        for(Id field:fields)if(!field || field==invalidCompletion)return false;
        return true;
    }
    static bool sameObservation(const ReflectionProbeFaceObservation& left,
        const ReflectionProbeFaceObservation& right)
    {
        return left.frame==right.frame && left.camera==right.camera && left.phase==right.phase &&
            left.face==right.face && left.extent.width==right.extent.width &&
            left.extent.height==right.extent.height && left.origin==right.origin &&
            left.view==right.view && left.projection==right.projection &&
            left.nearClip==right.nearClip && left.farClip==right.farClip && left.profile==right.profile;
    }
    static bool emptyCpuCube(const WaterProbeSnapshot& cube)
    {
        return !cube.frame() && !cube.revision() && !cube.resource() && !cube.arrayCubes() && cube.mips().empty();
    }
    HRESULT fail(HRESULT result,const char* stage,const std::string& detail={})
    {
        mDiagnostics=std::string(stage)+(detail.empty()?std::string{}:std::string(": ")+detail);
        return result;
    }
    bool sameDevice(ID3D12DeviceChild* object) const
    {
        Com<ID3D12Device> device;
        return object && SUCCEEDED(object->GetDevice(IID_PPV_ARGS(&device))) &&
            sameD3D12Device(mDevice.Get(),device.Get());
    }
    HRESULT validatePacket(ID3D12Device* device,ID3D12CommandQueue* queue,
        const ProbePbrSourcePacket& packet)
    {
        const auto& observed=packet.observation;
        const auto extent=packet.config.sourceExtent();
        const bool environment=packet.config.sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;
        const bool bump=environment || packet.config.sourceDomain==ReflectionProbeSourceDomain::BoundedBumpGeometry;
        const bool shiny=bump || packet.config.sourceDomain==ReflectionProbeSourceDomain::BoundedShinyGeometry;
        const bool fullbright=shiny || packet.config.sourceDomain==ReflectionProbeSourceDomain::BoundedFullbrightGeometry;
        const bool materials=fullbright || packet.config.sourceDomain==ReflectionProbeSourceDomain::BoundedMaterialGeometry;
        const bool mixed=materials || packet.config.sourceDomain==ReflectionProbeSourceDomain::BoundedOpaqueGeometry;
        if(!completeIdentity(packet.producerIdentity) || !packet.generation ||
            packet.generation==invalidCompletion || !packet.config.valid() ||
            (!mixed && packet.config.sourceDomain!=ReflectionProbeSourceDomain::BoundedPbrGeometry) ||
            packet.producerIdentity.queue!=identity(queue) ||
            !observed.frame || observed.frame==invalidCompletion ||
            !observed.camera || observed.camera==invalidCompletion || observed.face>=6 ||
            (observed.phase!=ReflectionProbeSourcePhase::Direct && observed.phase!=ReflectionProbeSourcePhase::Bounce) ||
            observed.extent.width!=extent.width || observed.extent.height!=extent.height ||
            !(observed.profile==reflectionProbeSourceProfile(packet.config,observed.phase)) ||
            !std::isfinite(observed.nearClip) || !std::isfinite(observed.farClip) ||
            observed.nearClip<=0 || observed.farClip<=observed.nearClip ||
            !reflectionProbeSourceMatrixValid(observed.view) ||
            !reflectionProbeSourceMatrixValid(observed.projection))
            return fail(E_INVALIDARG,"probe-pbr-source-identity-config-observation");
        for(float value:observed.origin)if(!std::isfinite(value))
            return fail(E_INVALIDARG,"probe-pbr-source-origin");
        Frame frame;frame.number=observed.frame;frame.reset=Reset::FirstFrame;frame.preExposure=1;
        std::string diagnostic;
        if(environment)
        {
            if(!probeEnvironmentBatchValid(packet.environment,observed,&diagnostic) ||
                packet.environment.skyPolicy.classicMode!=static_cast<int>(packet.lighting.classicMode))
                return fail(E_INVALIDARG,"probe-source-environment-admission",diagnostic);
        }
        else if(!probeEnvironmentInputEmpty(packet.environment))
            return fail(E_INVALIDARG,"probe-source-environment-domain");
        if(!packet.batches.empty() && !probePbrGeometryInputEmpty(packet.geometry,packet.view))
            return fail(E_INVALIDARG,"probe-pbr-source-ambiguous-geometry");
        if((mixed && (packet.batches.size()!=2 || packet.simpleBatches.size()!=2)) ||
            (!mixed && !packet.simpleBatches.empty()))return fail(E_INVALIDARG,"probe-source-simple-domain");
        if(!materials && (packet.legacyBatch.observed ||
            !probeLegacyGeometryInputEmpty(packet.legacyBatch.geometry,packet.legacyBatch.view)))
            return fail(E_INVALIDARG,"probe-source-material-domain");
        if(fullbright)
        {
            if(FAILED(validateProbeFullbrightSceneBatches(packet.fullbrightBatches,frame,extent,&diagnostic)))
                return fail(E_INVALIDARG,"probe-source-fullbright-admission",diagnostic);
        }
        else if(!packet.fullbrightBatches.empty())return fail(E_INVALIDARG,"probe-source-fullbright-domain");
        if(shiny)
        {
            if(FAILED(validateProbeFullbrightShinySceneBatch(packet.shinyBatch,frame,extent,&diagnostic)) ||
                (packet.shinyBatch.geometry.ready() && packet.shinyBatch.environmentTransform!=packet.pbr.environmentTransform))
                return fail(E_INVALIDARG,"probe-source-shiny-admission",diagnostic);
        }
        else if(packet.shinyBatch.observed || packet.shinyBatch.environmentTransform!=std::array<float,9>{} ||
            !probeShinySourceInputEmpty(packet.shinyBatch.geometry,packet.shinyBatch.view))
            return fail(E_INVALIDARG,"probe-source-shiny-domain");
        if(bump)
        {
            if(FAILED(validateProbePostBumpSceneBatch(packet.postBumpBatch,frame,extent,&diagnostic)))
                return fail(E_INVALIDARG,"probe-source-post-bump-admission",diagnostic);
        }
        else if(packet.bumpBatch.observed || packet.postBumpBatch.observed ||
            !probeBumpSourceInputEmpty(packet.bumpBatch.geometry,packet.bumpBatch.view) ||
            !probePostBumpSourceInputEmpty(packet.postBumpBatch.geometry,packet.postBumpBatch.view))
            return fail(E_INVALIDARG,"probe-source-bump-domain");
        const HRESULT geometryCheck=environment?
            ProbePbrGeometryFrame::validateEnvironmentScene(packet.batches,packet.simpleBatches,packet.legacyBatch,
                packet.bumpBatch,packet.environment,frame,extent,&diagnostic,true):(bump?
            ProbePbrGeometryFrame::validateBumpScene(packet.batches,packet.simpleBatches,packet.legacyBatch,
                packet.bumpBatch,frame,extent,&diagnostic,true):(materials?
            ProbePbrGeometryFrame::validateMaterialScene(packet.batches,packet.simpleBatches,packet.legacyBatch,frame,extent,&diagnostic,fullbright):
            (mixed?ProbePbrGeometryFrame::validateMixed(packet.batches,packet.simpleBatches,frame,extent,&diagnostic):
            (packet.batches.empty()?
                ProbePbrGeometryFrame::validate(packet.geometry,packet.view,frame,extent,&diagnostic):
                ProbePbrGeometryFrame::validateBatches(packet.batches,frame,extent,&diagnostic)))));
        if(FAILED(geometryCheck))return fail(geometryCheck,"probe-pbr-source-geometry-admission",diagnostic);
        if(fullbright)
        {
            std::size_t total=packet.legacyBatch.geometry.draws().size();
            if(environment)for(const auto& census:packet.environment.census)total+=census.captured;
            const GrassFrameView* materialView=nullptr;
            for(const auto& batch:packet.batches){total+=batch.geometry.draws().size();if(!materialView&&batch.geometry.ready())materialView=&batch.view;}
            for(const auto& batch:packet.simpleBatches){total+=batch.geometry.draws().size();if(!materialView&&batch.geometry.ready())materialView=&batch.view;}
            if(!materialView&&packet.legacyBatch.geometry.ready())materialView=&packet.legacyBatch.view;
            if(bump)
            {
                total+=packet.bumpBatch.geometry.draws().size()+packet.postBumpBatch.geometry.draws().size();
                if(!materialView && packet.bumpBatch.geometry.ready())materialView=&packet.bumpBatch.view;
                if(packet.postBumpBatch.geometry.ready() && packet.postBumpBatch.view.clear!=
                    (materialView?materialView->clear:std::array<float,4>{}))
                    return fail(E_INVALIDARG,"probe-source-post-bump-clear");
            }
            for(const auto& batch:packet.fullbrightBatches)
            {
                total+=batch.geometry.draws().size();
                if(batch.geometry.ready() && batch.view.clear!=(materialView?materialView->clear:std::array<float,4>{}))
                    return fail(E_INVALIDARG,"probe-source-fullbright-clear");
            }
            if(shiny)
            {
                total+=packet.shinyBatch.geometry.geometry().draws().size();
                if(packet.shinyBatch.geometry.ready() && packet.shinyBatch.view.clear!=
                    (materialView?materialView->clear:std::array<float,4>{}))
                    return fail(E_INVALIDARG,"probe-source-shiny-clear");
            }
            if(!total)return fail(E_INVALIDARG,"probe-source-all-families-empty");
        }
        std::size_t payload=0;
        SharedMipChargeTracker packetTracker;
        const auto charge=[&](std::size_t bytes) {
            if(bytes>ProbePbrViewerCapture::maxPayloadBytes-payload)return false;
            payload+=bytes;return true;
        };
        const auto chargeGeometry=[&](const auto& geometry,const GrassFrameView& view) {
            std::size_t bytes=0;
            return probeSourceGeometryPayload(geometry,view,bytes,ProbePbrViewerCapture::maxPayloadBytes,&packetTracker)&&charge(bytes);
        };
        if(!chargeGeometry(packet.geometry,packet.view))return fail(E_INVALIDARG,"probe-source-payload-limit");
        for(const auto& batch:packet.batches)
            if(!chargeGeometry(batch.geometry,batch.view))return fail(E_INVALIDARG,"probe-source-payload-limit");
        for(const auto& batch:packet.simpleBatches)
            if(!chargeGeometry(batch.geometry,batch.view))return fail(E_INVALIDARG,"probe-source-payload-limit");
        std::size_t legacyBytes=0;
        if(!probeSourceLegacyPayload(packet.legacyBatch.geometry,packet.legacyBatch.view,legacyBytes,
            ProbePbrViewerCapture::maxPayloadBytes,&packetTracker) || !charge(legacyBytes))
            return fail(E_INVALIDARG,"probe-source-material-payload-limit");
        for(const auto& batch:packet.fullbrightBatches)
        {
            std::size_t bytes=0;
            if(!probeSourceFullbrightPayload(batch.geometry,batch.view,bytes,
                ProbePbrViewerCapture::maxPayloadBytes,&packetTracker) || !charge(bytes))
                return fail(E_INVALIDARG,"probe-source-fullbright-payload-limit");
        }
        std::size_t shinyBytes=0;
        if(!probeSourceShinyPayload(packet.shinyBatch.geometry,packet.shinyBatch.view,shinyBytes,
            ProbePbrViewerCapture::maxPayloadBytes,&packetTracker) || !charge(shinyBytes))
            return fail(E_INVALIDARG,"probe-source-shiny-payload-limit");
        std::size_t bumpBytes=0,postBytes=0;
        if(!probeSourceLegacyPayload(packet.bumpBatch.geometry,packet.bumpBatch.view,bumpBytes,
            ProbePbrViewerCapture::maxPayloadBytes,&packetTracker) || !charge(bumpBytes) ||
            !probeSourcePostBumpPayload(packet.postBumpBatch.geometry,packet.postBumpBatch.view,postBytes,
                ProbePbrViewerCapture::maxPayloadBytes,&packetTracker) || !charge(postBytes))
            return fail(E_INVALIDARG,"probe-source-bump-payload-limit");
        std::size_t environmentBytes=0;
        if(!probeEnvironmentPayload(packet.environment,environmentBytes,
            ProbePbrViewerCapture::maxPayloadBytes,&packetTracker) || !charge(environmentBytes))
            return fail(E_INVALIDARG,"probe-source-environment-payload-limit");
        for(const auto* texture:{&packet.pbr.brdf,&packet.pbr.legacyLightFunc})
            for(const auto& mip:texture->mips)if(!packetTracker.charge(mip.bytes,charge))return fail(E_INVALIDARG,"probe-source-payload-limit");
        if(!packet.lighting.valid() || packet.lighting.preExposure!=1.f ||
            !packet.volume.validFor(observed.frame) || packet.volume.probeLevel()!=packet.config.probeLevel ||
            packet.updatingCube>=packet.volume.volume().arrayCubes() ||
            packet.bank.empty() || packet.bank.size()!=packet.volume.cubeIndices().size())
            return fail(E_INVALIDARG,"probe-pbr-source-frame-geometry-lighting-volume");
        bool foundUpdating=false;
        for(std::size_t index=0;index<packet.bank.size();++index)
        {
            const auto& element=packet.bank[index];
            const auto& expected=element.expectedIdentity;
            const bool bootstrap=!element.sourceBootstrap.empty();
            if(element.cubeIndex!=packet.volume.cubeIndices()[index] || (!bootstrap && (!completeIdentity(expected) ||
                expected.backend!=packet.producerIdentity.backend || expected.provider!=packet.producerIdentity.provider ||
                expected.queue!=packet.producerIdentity.queue ||
                (expected.defaultProbe==packet.producerIdentity.defaultProbe && element.cubeIndex!=packet.updatingCube))))
                return fail(E_INVALIDARG,"probe-pbr-source-bank-identity");
            for(std::size_t prior=0;prior<index;++prior)
                if(packet.bank[prior].cubeIndex==element.cubeIndex ||
                    (!bootstrap && packet.bank[prior].sourceBootstrap.empty() &&
                        packet.bank[prior].expectedIdentity.defaultProbe==expected.defaultProbe))
                    return fail(E_INVALIDARG,"probe-pbr-source-bank-duplicate");
            const bool updating=element.cubeIndex==packet.updatingCube;
            if(bootstrap)
            {
                if(updating || !(expected==ReflectionProbeUpdateIdentity{}) || element.publication.witness ||
                    !element.publication.radiance.empty() || !element.publication.irradiance.empty() ||
                    !reflectionProbeSourceBootstrapCompatible(element.sourceBootstrap,device,identity(queue),
                        packet.producerIdentity.backend,packet.producerIdentity.provider,packet.sourceManagerEpoch,packet.config))
                    return fail(E_INVALIDARG,"probe-pbr-source-neutral-bootstrap");
                continue;
            }
            if(updating)
            {
                if(foundUpdating || !(expected==packet.producerIdentity))
                    return fail(E_INVALIDARG,"probe-pbr-source-updating-identity");
                foundUpdating=true;
            }
            const auto& publication=element.publication;
            if(!updating || publication.witness)
            {
                if(!publication.valid() || !(publication.witness->identity==expected) ||
                    (updating?!(publication.witness->config==packet.config):
                        !reflectionProbeSourceStorageCompatible(packet.config,publication.witness->config)) ||
                    !publication.witness->generation || publication.witness->generation==invalidCompletion ||
                    !publication.witness->completedFence || publication.witness->completedFence==invalidCompletion ||
                    !publication.radiance.matchesDevice(device) || !publication.irradiance.matchesDevice(device) ||
                    !publication.radiance.matches(publication.witness->radiance) ||
                    !publication.irradiance.matches(publication.witness->irradiance) ||
                    (updating && publication.witness->generation>=packet.generation))
                    return fail(E_INVALIDARG,"probe-pbr-source-bank-publication");
            }
            else if(!publication.radiance.empty() || !publication.irradiance.empty())
                return fail(E_INVALIDARG,"probe-pbr-source-bootstrap-partial-publication");
        }
        // A source camera may sample only the default and other probes.
        // Its callback pair is still validated when recording, but an absent
        // own row must not be fabricated in the captured spatial selector.
        const auto& retainedPrior=packet.updatingPublication;
        const bool priorEmpty=!retainedPrior.witness && retainedPrior.radiance.empty() && retainedPrior.irradiance.empty();
        if(foundUpdating && !priorEmpty)
            return fail(E_INVALIDARG,"probe-pbr-source-unexpected-unsampled-prior");
        if(!foundUpdating && !priorEmpty)
        {
            if(!retainedPrior.valid() || !(retainedPrior.witness->identity==packet.producerIdentity) ||
                !(retainedPrior.witness->config==packet.config) || !retainedPrior.witness->generation ||
                retainedPrior.witness->generation>=packet.generation || !retainedPrior.witness->completedFence ||
                retainedPrior.witness->completedFence==invalidCompletion ||
                !retainedPrior.radiance.matchesDevice(device) || !retainedPrior.irradiance.matchesDevice(device) ||
                !retainedPrior.radiance.matches(retainedPrior.witness->radiance) ||
                !retainedPrior.irradiance.matches(retainedPrior.witness->irradiance))
                return fail(E_INVALIDARG,"probe-pbr-source-unsampled-prior-publication");
            const auto& rad=retainedPrior.radiance.info();const auto& irr=retainedPrior.irradiance.info();
            const auto& radOwner=retainedPrior.witness->radiance.owner();
            const auto& irrOwner=retainedPrior.witness->irradiance.owner();
            if(!(rad.identity==packet.producerIdentity) || !(irr.identity==packet.producerIdentity) ||
                rad.kind!=ReflectionProbeArtifactKind::Radiance || irr.kind!=ReflectionProbeArtifactKind::Irradiance ||
                rad.phase!=ReflectionProbeSourcePhase::Bounce || irr.phase!=ReflectionProbeSourcePhase::Direct ||
                rad.generation!=retainedPrior.witness->generation || irr.generation!=retainedPrior.witness->generation ||
                rad.extent.width!=packet.config.resolution || rad.extent.height!=packet.config.resolution ||
                rad.mipLevels!=packet.config.radianceMipLevels() || irr.extent.width!=16 || irr.extent.height!=16 ||
                irr.mipLevels!=1 || rad.face || irr.face || rad.resource==irr.resource || radOwner.get()==irrOwner.get() ||
                (!radOwner.owner_before(irrOwner) && !irrOwner.owner_before(radOwner)) ||
                retainedPrior.radiance.srv().Format!=retainedPrior.irradiance.srv().Format)
                return fail(E_INVALIDARG,"probe-pbr-source-unsampled-prior-artifacts");
            Id previousFence=0;
            for(std::size_t index=0;index<retainedPrior.witness->faces.size();++index)
            {
                const auto& face=retainedPrior.witness->faces[index];const auto& eye=face.observation;
                const auto phase=index<6?ReflectionProbeSourcePhase::Direct:ReflectionProbeSourcePhase::Bounce;
                if(!face.resource || face.resource==invalidCompletion || face.submittedFence<=previousFence ||
                    face.submittedFence>retainedPrior.witness->completedFence || !eye.frame || eye.frame==invalidCompletion ||
                    !eye.camera || eye.camera==invalidCompletion || eye.face!=index%6 || eye.phase!=phase ||
                    eye.extent.width!=extent.width || eye.extent.height!=extent.height ||
                    !(eye.profile==reflectionProbeSourceProfile(packet.config,phase)) ||
                    !std::isfinite(eye.nearClip) || !std::isfinite(eye.farClip) ||
                    eye.nearClip<=0 || eye.farClip<=eye.nearClip ||
                    !reflectionProbeSourceMatrixValid(eye.view) || !reflectionProbeSourceMatrixValid(eye.projection))
                    return fail(E_INVALIDARG,"probe-pbr-source-unsampled-prior-faces");
                for(float value:eye.origin)if(!std::isfinite(value))
                    return fail(E_INVALIDARG,"probe-pbr-source-unsampled-prior-origin");
                previousFence=face.submittedFence;
            }
        }
        const auto& pbr=packet.pbr;
        const auto& global=packet.volume.volume().influences()[0];
        if(pbr.frame!=observed.frame || !pbr.probesEnabled || pbr.class2CpuSky ||
            !emptyCpuCube(pbr.radiance) || !emptyCpuCube(pbr.irradiance) ||
            pbr.brdf.role!=SkyTextureRole::Environment || pbr.brdf.validate()!=SkyTextureCheck::Ready ||
            (mixed?!pbr.hasLegacyLightFunc():!pbr.legacyLightFunc.mips.empty()) ||
            pbr.inverseProjection!=terrainLightingInverseProjection(observed.projection) ||
            pbr.environmentTransform!=packet.volume.environmentTransform() ||
            pbr.maxProbeLod!=static_cast<float>(packet.config.radianceMipLevels()-1) ||
            pbr.radianceScale!=global.parameters[1] || pbr.irradianceScale!=global.parameters[0] ||
            !std::isfinite(pbr.radianceScale) || pbr.radianceScale<0 || pbr.radianceScale>64 ||
            !std::isfinite(pbr.irradianceScale) || pbr.irradianceScale<0 || pbr.irradianceScale>64 ||
            pbr.defaultProbeRadius!=4096.f || pbr.defaultProbeRadius!=global.sphere[3] ||
            !std::equal(pbr.defaultProbeCenterEye.begin(),pbr.defaultProbeCenterEye.end(),global.sphere.begin()))
            return fail(E_INVALIDARG,"probe-pbr-source-pbr-metadata-cpu-cubes");
        return S_OK;
    }
    HRESULT createInternal(ID3D12Device* device,ID3D12CommandQueue* queue,
        const ProbePbrSourcePacket* packet,ProbePbrSourcePacket* movable=nullptr)
    {
        if(!device || !queue || !packet || queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT)
            return fail(E_INVALIDARG,"probe-pbr-source-device-queue-packet");
        Com<IUnknown> deviceIdentity;Com<ID3D12Device> queueDevice;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&deviceIdentity));
        if(FAILED(hr))return fail(hr,"probe-pbr-source-device-identity");
        hr=queue->GetDevice(IID_PPV_ARGS(&queueDevice));
        if(FAILED(hr) || !sameD3D12Device(device,queueDevice.Get()))
            return fail(E_INVALIDARG,"probe-pbr-source-queue-device");
        hr=validatePacket(device,queue,*packet);if(FAILED(hr))return hr;
        // A shared_ptr<const T> may still alias a caller's mutable T. Freeze
        // independently owned geometry, assets, views and metadata before
        // committing this callback; only immutable native leases are shared.
        auto ownedPacket=movable?std::make_shared<ProbePbrSourcePacket>(std::move(*movable)):
            std::make_shared<ProbePbrSourcePacket>(*packet);
        if(ownedPacket->updatingPublication.witness)
            ownedPacket->updatingPublication.witness=std::make_shared<const ReflectionProbePublishedGeneration>(*ownedPacket->updatingPublication.witness);
        hr=mCopies.create(device);if(FAILED(hr))return fail(hr,"probe-pbr-source-row-copy-create");
        mDevice=device;mQueue=queue;mDeviceIdentity=std::move(deviceIdentity);mPacket=std::move(ownedPacket);
        mCreated=true;return S_OK;
    }
    HRESULT recordInternal(ID3D12GraphicsCommandList* list,ID3D12Resource* target,
        D3D12_CPU_DESCRIPTOR_HANDLE rtv,const ReflectionProbeFaceObservation& observation,
        const ReflectionProbeGpuSourceInputs& environment)
    {
        if(!mCreated || !mPacket || !list || !target || !rtv.ptr ||
            list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !sameDevice(list) || !sameDevice(target) ||
            !sameObservation(observation,mPacket->observation) ||
            !environment.matchesDevice(mDevice.Get()) || !environment.matchesIdentity(mPacket->producerIdentity) ||
            environment.aliases(target))
            return fail(E_INVALIDARG,"probe-pbr-source-callback-scope");
        const auto desc=target->GetDesc();const auto extent=observation.extent;
        if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width!=extent.width ||
            desc.Height!=extent.height || desc.DepthOrArraySize!=1 || desc.MipLevels!=1 ||
            desc.SampleDesc.Count!=1 || desc.SampleDesc.Quality ||
            desc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
            !(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
            (desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE))
            return fail(E_INVALIDARG,"probe-pbr-source-hdr-target");
        for(const auto& element:mPacket->bank)
            if(element.publication.radiance.aliases(target) || element.publication.irradiance.aliases(target) ||
                (!element.sourceBootstrap.empty() && (element.sourceBootstrap.radiance().aliases(target) ||
                    element.sourceBootstrap.irradiance().aliases(target))))
                return fail(E_INVALIDARG,"probe-pbr-source-target-feedback-alias");
        const bool selectedSelf=std::any_of(mPacket->bank.begin(),mPacket->bank.end(),
            [&](const NativeSpatialProbeElement& element){return element.cubeIndex==mPacket->updatingCube;});
        if(!selectedSelf)
        {
            const auto& prior=mPacket->updatingPublication;
            if(prior.witness)
            {
                if(!prior.radiance.matches(environment.radiance.artifact()) ||
                    (observation.phase==ReflectionProbeSourcePhase::Direct &&
                        !prior.irradiance.matches(environment.irradiance.artifact())))
                    return fail(E_INVALIDARG,"probe-pbr-source-unsampled-prior-callback");
            }
            else if(environment.radiance.info().kind!=ReflectionProbeArtifactKind::ClearedRadiance ||
                environment.radiance.info().generation)
                return fail(E_INVALIDARG,"probe-pbr-source-unsampled-prior-missing");
        }
        // The actual producer callback supplies the prior/fresh pair. This
        // source bank validates its phase, generation, scalars and all retained
        // complete publications before recording any native copy or draw.
        mFeedback=std::make_shared<NativeSourceSpatialProbeResources>();
        HRESULT hr=mFeedback->create(mDevice.Get(),mQueue.Get(),mPacket->volume,mPacket->bank,
            mPacket->updatingCube,mPacket->generation,observation.phase,environment,mPacket->config,mPacket->sourceManagerEpoch);
        if(FAILED(hr))return fail(hr,"probe-pbr-source-feedback-create");
        if(!mFeedback->record(list,mQueue.Get()))return fail(E_FAIL,"probe-pbr-source-feedback-record");
        mBinding=mFeedback->binding();
        if(!mBinding || !mBinding->validFor(mDevice.Get(),list,observation.frame))
            return fail(E_INVALIDARG,"probe-pbr-source-feedback-binding");
        Frame frame;frame.number=observation.frame;frame.reset=Reset::FirstFrame;frame.preExposure=1;
        std::string diagnostic;
        const bool hasEnvironment=mPacket->config.sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;
        const bool bump=hasEnvironment || mPacket->config.sourceDomain==ReflectionProbeSourceDomain::BoundedBumpGeometry;
        const bool shiny=bump || mPacket->config.sourceDomain==ReflectionProbeSourceDomain::BoundedShinyGeometry;
        const bool fullbright=shiny || mPacket->config.sourceDomain==ReflectionProbeSourceDomain::BoundedFullbrightGeometry;
        const bool materials=fullbright || mPacket->config.sourceDomain==ReflectionProbeSourceDomain::BoundedMaterialGeometry;
        const bool mixed=materials || mPacket->config.sourceDomain==ReflectionProbeSourceDomain::BoundedOpaqueGeometry;
        if(hasEnvironment)
        {
            hr=mSky.record(mDevice.Get(),list,mPacket->environment,observation,&diagnostic);
            if(FAILED(hr))return fail(hr,"probe-source-environment-sky",diagnostic);
        }
        hr=hasEnvironment?mGeometry.recordEnvironmentScene(mDevice.Get(),list,mPacket->batches,mPacket->simpleBatches,
            mPacket->legacyBatch,mPacket->bumpBatch,mPacket->environment,frame,extent,&diagnostic,true):
            (bump?mGeometry.recordBumpScene(mDevice.Get(),list,mPacket->batches,mPacket->simpleBatches,
            mPacket->legacyBatch,mPacket->bumpBatch,frame,extent,&diagnostic,true):
            (materials?mGeometry.recordMaterialScene(mDevice.Get(),list,mPacket->batches,mPacket->simpleBatches,
            mPacket->legacyBatch,frame,extent,&diagnostic,fullbright):
            (mixed?mGeometry.recordMixed(mDevice.Get(),list,mPacket->batches,mPacket->simpleBatches,frame,extent,&diagnostic):
            (mPacket->batches.empty()?
                mGeometry.record(mDevice.Get(),list,mPacket->geometry,mPacket->view,frame,extent,&diagnostic):
                mGeometry.recordBatches(mDevice.Get(),list,mPacket->batches,frame,extent,&diagnostic)))));
        if(FAILED(hr))return fail(hr,"probe-pbr-source-geometry",diagnostic);
        hr=mLighting.record(mDevice.Get(),list,mGeometry.deferred(),mPacket->lighting,&diagnostic,
            nullptr,nullptr,nullptr,nullptr,nullptr,&mPacket->pbr,false,nullptr,nullptr,nullptr,nullptr,nullptr,
            {},nullptr,nullptr,false,false,nullptr,true,mBinding,mixed);
        if(FAILED(hr))return fail(hr,"probe-pbr-source-lighting",diagnostic);
        if(hasEnvironment)
        {
            hr=mSky.compose(list,mLighting.color(),mGeometry.deferred().depth());
            if(FAILED(hr))return fail(hr,"probe-source-environment-background");
        }
        if(bump)
        {
            hr=mBumpPost.create(mDevice.Get(),list,mPacket->fullbrightBatches,mPacket->shinyBatch,mPacket->postBumpBatch,
                frame,extent,mPacket->pbr,mBinding,&diagnostic);
            if(FAILED(hr))return fail(hr,"probe-source-bump-post-create",diagnostic);
            hr=mBumpPost.record(list,mLighting.color(),mGeometry.deferred().depth(),&diagnostic);
            if(FAILED(hr))return fail(hr,"probe-source-bump-post-record",diagnostic);
        }
        else if(fullbright)
        {
            hr=mFullbright.create(mDevice.Get(),mPacket->fullbrightBatches,frame,extent,&diagnostic);
            if(FAILED(hr))return fail(hr,"probe-source-fullbright-create",diagnostic);
            hr=shiny?mFullbright.recordFamily(list,mLighting.color(),mGeometry.deferred().depth(),0,&diagnostic):
                mFullbright.record(list,mLighting.color(),mGeometry.deferred().depth(),&diagnostic);
            if(FAILED(hr))return fail(hr,"probe-source-fullbright-record",diagnostic);
            if(shiny)
            {
                hr=mShiny.create(mDevice.Get(),list,mPacket->shinyBatch,frame,extent,mPacket->pbr,mBinding,&diagnostic);
                if(FAILED(hr))return fail(hr,"probe-source-shiny-create",diagnostic);
                hr=mShiny.record(list,mLighting.color(),mGeometry.deferred().depth(),&diagnostic);
                if(FAILED(hr))return fail(hr,"probe-source-shiny-record",diagnostic);
                hr=mFullbright.recordFamily(list,mLighting.color(),mGeometry.deferred().depth(),1,&diagnostic);
                if(FAILED(hr))return fail(hr,"probe-source-fullbright-mask-record",diagnostic);
            }
        }
        // Lighting's public boundary is COPY_SOURCE. The existing row converter
        // accepts/returns RENDER_TARGET, so restore both contracts explicitly.
        reflection_probe_source_detail::transition(list,mLighting.color(),D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_RENDER_TARGET);
        mCopies.flipColor(mDevice.Get(),list,mLighting.color(),rtv,extent);
        reflection_probe_source_detail::transition(list,mLighting.color(),D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        mRecorded=true;return S_OK;
    }
public:
    ProbePbrSourceDraw()=default;
    ProbePbrSourceDraw(const ProbePbrSourceDraw&)=delete;
    ProbePbrSourceDraw& operator=(const ProbePbrSourceDraw&)=delete;
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,
        std::shared_ptr<const ProbePbrSourcePacket> packet,std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();
        if(mCreateAttempted)
        {
            const HRESULT hr=fail(E_UNEXPECTED,"probe-pbr-source-create-already-attempted");
            if(diagnostics)*diagnostics=mDiagnostics;return hr;
        }
        mCreateAttempted=true;mDiagnostics.clear();HRESULT hr=E_FAIL;
        try{hr=createInternal(device,queue,packet.get(),nullptr);}
        catch(const std::bad_alloc&){hr=fail(E_OUTOFMEMORY,"probe-pbr-source-create-allocation");}
        if(diagnostics)*diagnostics=mDiagnostics;return hr;
    }
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,
        ProbePbrSourcePacket&& packet,std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();
        if(mCreateAttempted)
        {
            const HRESULT hr=fail(E_UNEXPECTED,"probe-pbr-source-create-already-attempted");
            if(diagnostics)*diagnostics=mDiagnostics;return hr;
        }
        mCreateAttempted=true;mDiagnostics.clear();HRESULT hr=E_FAIL;
        try{hr=createInternal(device,queue,&packet,&packet);}
        catch(const std::bad_alloc&){hr=fail(E_OUTOFMEMORY,"probe-pbr-source-create-allocation");}
        if(diagnostics)*diagnostics=mDiagnostics;return hr;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* target,
        D3D12_CPU_DESCRIPTOR_HANDLE rtv,const ReflectionProbeFaceObservation& observation,
        const ReflectionProbeGpuSourceInputs& environment) override
    {
        if(mAttempted)return fail(E_UNEXPECTED,"probe-pbr-source-record-already-attempted");
        mAttempted=true;mDiagnostics.clear();
        try{return recordInternal(list,target,rtv,observation,environment);}
        catch(const std::bad_alloc&){return fail(E_OUTOFMEMORY,"probe-pbr-source-record-allocation");}
    }
    bool created() const {return mCreated;}
    bool attempted() const {return mAttempted;}
    bool recorded() const {return mRecorded;}
    const std::string& diagnostics() const {return mDiagnostics;}
    const ProbePbrGeometryFrame& geometryFrame() const {return mGeometry;}
    const TerrainLightingDiagnosticFrame& lightingFrame() const {return mLighting;}
    const std::shared_ptr<const NativeSpatialProbeBinding>& feedbackBinding() const {return mBinding;}
};
}
