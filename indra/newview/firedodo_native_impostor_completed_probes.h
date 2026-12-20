// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native admission for an immutable source-camera completed probe selection.
// This freezes handles/metadata only, without GPU allocation or recording.
#pragma once
#include "firedodo_native_impostor_modern_source.h"
#include "firedodo_native_probe_publication_registry.h"

namespace firedodo_native
{
struct ImpostorCompletedProbeFactory
{
    static bool sameObject(IUnknown* a,IUnknown* b)
    {
        Microsoft::WRL::ComPtr<IUnknown> x,y;
        return a && b && SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&x))) &&
            SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&y))) && x.Get()==y.Get();
    }
    template<class Identity> static bool make(ID3D12Device* device,ID3D12CommandQueue* queue,
        const NativeProbeOrdinaryResolution& resolution,const Identity& identity,Id sourceEpoch,
        ImpostorModernSourceNativeInputs& output,const std::array<float,16>* sourceProjectionGL)
    {
        try
        {
            // A caller may borrow this resolution from output's prior seal.
            const auto retained=resolution;
            const auto projection=sourceProjectionGL?*sourceProjectionGL:std::array<float,16>{};
            output={};
            if(!device || !queue || !identity.valid() || !sourceEpoch || sourceEpoch==invalidCompletion ||
                !sourceProjectionGL || !probeOrdinaryViewValid(projection) || !retained.ready() ||
                retained.elements.size()>9 || !sameObject(device,retained.device.Get()) ||
                !sameObject(queue,retained.queue.Get()))return false;
            const auto& first=retained.elements[0];
            NativeProbePublicationRegistry validation;
            if(validation.reset(device,queue,first.expectedIdentity.backend,first.expectedIdentity.provider,
                retained.selection.managerEpoch)!=NativeProbeRegistryCheck::Ready)return false;
            for(const auto& element:retained.elements)
            {
                const ProbeSourceIdentity* source=nullptr;
                for(const auto& row:retained.selection.rows)if(row.cubeIndex==static_cast<std::int32_t>(element.cubeIndex))source=&row;
                if(!source || !element.publication.witness || !element.sourceBootstrap.empty() ||
                    validation.publish(*source,element.expectedIdentity,element.publication.witness->config,
                        element.publication)!=NativeProbeRegistryCheck::Ready)return false;
            }
            NativeProbeOrdinaryResolution frozen;
            if(validation.resolveOrdinary(retained.selection,frozen)!=NativeProbeRegistryCheck::Ready)return false;
            auto completed=std::make_shared<ImpostorModernSourceNativeInputs::CompletedSelection>();
            completed->selection=frozen.selection;completed->projectionGL=projection;
            completed->identity={{identity.avatar,identity.resource,identity.generation,identity.backend}};
            completed->sourceEpoch=sourceEpoch;
            for(const auto& element:frozen.elements)completed->publications.push_back(element.publication.witness);
            auto native=std::make_shared<const NativeProbeOrdinaryResolution>(std::move(frozen));
            completed->resolution=native;
            ImpostorModernSourceNativeInputs candidate;
            ReflectionProbeGpuSourceInputs defaults;
            defaults.radiance=native->elements[0].publication.radiance;defaults.irradiance=native->elements[0].publication.irradiance;
            const auto& global=native->selection.spatial.volume().influences()[0];
            defaults.radianceScale=global.parameters[1];defaults.irradianceScale=global.parameters[0];
            candidate.mMetadata=defaults.metadata();candidate.mPublication=completed->publications[0];
            candidate.mGpuInputs=std::make_shared<const ReflectionProbeGpuSourceInputs>(defaults);
            candidate.mCompleted=std::move(completed);
            // Includes the registry's private original-selection seal. Its
            // fixed payload is smaller than a second public resolution.
            candidate.mGpuHandleBytes=sizeof(ReflectionProbeGpuSourceInputs)+2*sizeof(NativeProbeOrdinaryResolution)+
                sizeof(ImpostorModernSourceNativeInputs::CompletedSelection)+
                native->elements.size()*(2*sizeof(NativeSpatialProbeElement)+sizeof(ReflectionProbePublishedGeneration)+
                    sizeof(std::shared_ptr<const ReflectionProbePublishedGeneration>))+
                3*native->selection.spatial.volumeBytes().size()+3*native->selection.rows.size()*sizeof(ProbeSourceIdentity)+
                3*native->selection.spatial.cubeIndices().size()*sizeof(std::uint32_t)+
                3*native->selection.spatial.volume().influences().size()*sizeof(WaterProbeInfluence)+
                3*native->selection.spatial.volume().neighborCount()*sizeof(std::int32_t);
            if(!candidate.valid() || !candidate.sourceScopeMatches(identity,sourceEpoch))return false;
            output=std::move(candidate);return true;
        }
        catch(...){output={};return false;}
    }
};
template<class Identity> inline bool makeImpostorCompletedProbeInputs(ID3D12Device* device,ID3D12CommandQueue* queue,
    const NativeProbeOrdinaryResolution& resolution,const Identity& identity,Id sourceEpoch,
    ImpostorModernSourceNativeInputs& output,const std::array<float,16>* sourceProjectionGL=nullptr)
{return ImpostorCompletedProbeFactory::make(device,queue,resolution,identity,sourceEpoch,output,sourceProjectionGL);}
}
