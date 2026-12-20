// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Sealed CPU source contribution -> owned native source packet.
#pragma once
#include "firedodo_native_probe_publication_registry.h"
#include "firedodo_native_probe_pbr_source.h"

namespace firedodo_native
{
// This boundary revalidates public metadata rather than trusting a Ready flag.
// It performs no recording/submission and imports no rendered GL image. A live
// manager must separately check that its selection is still current before use.
inline bool makeProbePbrSourcePacket(const ProbePbrCapturedFace& capture,
    const NativeProbeSourceResolution& resolution,
    ProbePbrSourcePacket& output,std::string* diagnostic=nullptr)
{
    output={};
    const auto reject=[&](const char* reason) {
        if(diagnostic)*diagnostic=reason;
        return false;
    };
    try
    {
        if(!resolution.ready() || resolution.source!=capture.source.identity ||
            !(resolution.config==capture.config) || resolution.sources.empty() ||
            resolution.sources.size()!=resolution.elements.size())
            return reject("probe-pbr-transport-scope");
        const auto& a=resolution.volume;const auto& b=capture.spatial;
        if(!a.ready() || !b.ready() || a.frame()!=b.frame() || a.revision()!=b.revision() ||
            a.probeLevel()!=b.probeLevel() || a.cubeIndices()!=b.cubeIndices() ||
            a.environmentTransform()!=b.environmentTransform())
            return reject("probe-pbr-transport-spatial-scope");
        const auto& av=a.volume();const auto& bv=b.volume();
        if(av.resource()!=bv.resource() || av.arrayCubes()!=bv.arrayCubes() ||
            av.frame()!=bv.frame() || av.revision()!=bv.revision() || av.buckets()!=bv.buckets() ||
            av.influences().size()!=bv.influences().size())
            return reject("probe-pbr-transport-spatial-metadata");
        for(std::size_t index=0;index<av.influences().size();++index)
        {
            const auto& x=av.influences()[index];const auto& y=bv.influences()[index];
            if(x.box!=y.box || x.sphere!=y.sphere || x.parameters!=y.parameters ||
                x.index!=y.index || x.neighbors!=y.neighbors)
                return reject("probe-pbr-transport-spatial-row");
        }
        NativeProbePublicationRegistry validation;
        if(validation.reset(resolution.device.Get(),resolution.queue.Get(),
            resolution.producerIdentity.backend,resolution.producerIdentity.provider,
            resolution.source.managerEpoch,diagnostic)!=NativeProbeRegistryCheck::Ready)
            return false;
        const bool selectedSelf=std::find(resolution.sources.begin(),resolution.sources.end(),resolution.source)!=resolution.sources.end();
        const auto& retainedPrior=resolution.updatingPublication;
        const bool priorEmpty=!retainedPrior.witness && retainedPrior.radiance.empty() && retainedPrior.irradiance.empty();
        if(selectedSelf && !priorEmpty)return reject("probe-pbr-transport-unexpected-unsampled-prior");
        if(!selectedSelf && !priorEmpty)
        {
            if(!retainedPrior.witness)return reject("probe-pbr-transport-partial-unsampled-prior");
            if(validation.publish(resolution.source,resolution.producerIdentity,resolution.config,
                retainedPrior,diagnostic)!=NativeProbeRegistryCheck::Ready)return false;
        }
        for(std::size_t index=0;index<resolution.elements.size();++index)
        {
            const auto& source=resolution.sources[index];const auto& element=resolution.elements[index];
            if(source.cubeIndex<0 || static_cast<std::uint32_t>(source.cubeIndex)!=element.cubeIndex ||
                element.cubeIndex!=a.cubeIndices()[index])
                return reject("probe-pbr-transport-source-order");
            if(!element.sourceBootstrap.empty())
            {
                if(source==resolution.source || !(element.expectedIdentity==ReflectionProbeUpdateIdentity{}) ||
                    element.publication.witness || !element.publication.radiance.empty() || !element.publication.irradiance.empty() ||
                    validation.installBootstrap(source,capture.config,element.sourceBootstrap,diagnostic)!=NativeProbeRegistryCheck::Ready)
                    return reject("probe-pbr-transport-neutral-bootstrap");
            }
            else if(element.expectedIdentity.defaultProbe!=source.sourceSerial)
                return reject("probe-pbr-transport-source-producer");
            else if(element.publication.witness)
            {
                if(validation.publish(source,element.expectedIdentity,element.publication.witness->config,
                    element.publication,diagnostic)!=NativeProbeRegistryCheck::Ready)return false;
            }
            else if(source!=resolution.source || !element.publication.radiance.empty() ||
                !element.publication.irradiance.empty() || !(element.expectedIdentity==resolution.producerIdentity))
                return reject("probe-pbr-transport-partial-publication");
        }
        NativeProbeSourceResolution checked;
        if(validation.resolve(capture,resolution.source,resolution.producerIdentity,resolution.generation,
            resolution.updating,checked,diagnostic)!=NativeProbeRegistryCheck::Ready)return false;
        if(checked.sources!=resolution.sources)return reject("probe-pbr-transport-selection-order");
        ProbePbrSourcePacket next;
        next.sourceManagerEpoch=checked.source.managerEpoch;
        next.producerIdentity=checked.producerIdentity;next.generation=checked.generation;
        next.config=checked.config;next.observation=capture.camera;next.volume=checked.volume;
        next.bank=std::move(checked.elements);next.updatingCube=static_cast<std::uint32_t>(checked.source.cubeIndex);
        next.updatingPublication=std::move(checked.updatingPublication);
        next.lighting=capture.lighting;next.pbr=capture.pbr;
        next.batches.reserve(capture.batches.size());
        for(unsigned index=0;index<capture.batches.size();++index)
        {
            const auto& input=capture.batches[index];ProbePbrGeometryBatch batch;
            batch.mode=index?PbrMeshMode::AlphaMask:PbrMeshMode::Opaque;
            batch.observed=input.observed;batch.geometry=input.geometry;batch.view=input.view;
            next.batches.push_back(std::move(batch));
        }
        const bool environment=capture.config.sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;
        const bool bump=environment || capture.config.sourceDomain==ReflectionProbeSourceDomain::BoundedBumpGeometry;
        const bool shiny=bump || capture.config.sourceDomain==ReflectionProbeSourceDomain::BoundedShinyGeometry;
        const bool fullbright=shiny || capture.config.sourceDomain==ReflectionProbeSourceDomain::BoundedFullbrightGeometry;
        const bool materials=fullbright || capture.config.sourceDomain==ReflectionProbeSourceDomain::BoundedMaterialGeometry;
        const bool mixed=materials || capture.config.sourceDomain==ReflectionProbeSourceDomain::BoundedOpaqueGeometry;
        if(mixed)for(unsigned index=0;index<capture.simpleBatches.size();++index)
        {
            const auto& input=capture.simpleBatches[index];ProbeSimpleGeometryBatch batch;
            batch.mode=index?TexturedMeshMode::AlphaMask:TexturedMeshMode::OpaqueSimple;
            batch.observed=input.observed;batch.geometry=input.geometry;batch.view=input.view;
            next.simpleBatches.push_back(std::move(batch));
        }
        if(materials)
        {
            const auto& input=capture.legacyBatch;auto& batch=next.legacyBatch;
            batch.observed=input.observed;batch.geometry=input.geometry;batch.view=input.view;
        }
        if(fullbright)for(unsigned index=0;index<capture.fullbrightBatches.size();++index)
        {
            const auto& input=capture.fullbrightBatches[index];ProbeFullbrightSceneBatch batch;
            batch.alphaMask=index!=0;batch.observed=input.observed;batch.geometry=input.geometry;batch.view=input.view;
            next.fullbrightBatches.push_back(std::move(batch));
        }
        if(shiny)
        {
            const auto& input=capture.shinyBatch;auto& batch=next.shinyBatch;
            batch.observed=input.observed;batch.geometry=input.geometry;batch.view=input.view;
            batch.environmentTransform=input.environmentTransform;
        }
        if(bump)
        {
            next.bumpBatch.observed=capture.bumpBatch.observed;
            next.bumpBatch.geometry=capture.bumpBatch.geometry;next.bumpBatch.view=capture.bumpBatch.view;
            next.postBumpBatch.observed=capture.postBumpBatch.observed;
            next.postBumpBatch.geometry=capture.postBumpBatch.geometry;next.postBumpBatch.view=capture.postBumpBatch.view;
        }
        if(environment)next.environment=capture.environment;
        Frame frame;frame.number=capture.source.frame;frame.reset=Reset::FirstFrame;
        if(FAILED(environment?
            ProbePbrGeometryFrame::validateEnvironmentScene(next.batches,next.simpleBatches,next.legacyBatch,next.bumpBatch,
                next.environment,frame,capture.camera.extent,diagnostic,true):(bump?
            ProbePbrGeometryFrame::validateBumpScene(next.batches,next.simpleBatches,next.legacyBatch,next.bumpBatch,
                frame,capture.camera.extent,diagnostic,true):(materials?
            ProbePbrGeometryFrame::validateMaterialScene(next.batches,next.simpleBatches,next.legacyBatch,
                frame,capture.camera.extent,diagnostic,fullbright):(mixed?
            ProbePbrGeometryFrame::validateMixed(next.batches,next.simpleBatches,frame,capture.camera.extent,diagnostic):
            ProbePbrGeometryFrame::validateBatches(next.batches,frame,capture.camera.extent,diagnostic))))))
            return false;
        if(environment && !probeEnvironmentBatchValid(next.environment,capture.camera,diagnostic))return false;
        if(fullbright && FAILED(validateProbeFullbrightSceneBatches(next.fullbrightBatches,frame,capture.camera.extent,diagnostic)))
            return false;
        if(shiny && FAILED(validateProbeFullbrightShinySceneBatch(next.shinyBatch,frame,capture.camera.extent,diagnostic)))
            return false;
        if(bump && FAILED(validateProbePostBumpSceneBatch(next.postBumpBatch,frame,capture.camera.extent,diagnostic)))
            return false;
        output=std::move(next);if(diagnostic)*diagnostic="ready";return true;
    }
    catch(...){return reject("probe-pbr-transport-allocation");}
}

inline bool makeProbePbrSourcePacket(const ProbePbrCapturedFace& capture,
    const NativeProbeSourceResolution& resolution,
    std::shared_ptr<const ProbePbrSourcePacket>& output,std::string* diagnostic=nullptr)
{
    output.reset();
    try
    {
        auto next=std::make_shared<ProbePbrSourcePacket>();
        if(!makeProbePbrSourcePacket(capture,resolution,*next,diagnostic))return false;
        output=std::move(next);return true;
    }
    catch(...){if(diagnostic)*diagnostic="probe-pbr-transport-allocation";return false;}
}
}
