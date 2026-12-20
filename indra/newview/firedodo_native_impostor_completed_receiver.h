// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_completed_probes.h"
#include "firedodo_native_probe_ordinary_receiver.h"

namespace firedodo_native
{
template<class Source>
inline const ImpostorModernSourceNativeInputs* impostorCompletedSourceBinding(const Source& source)
{
    for(const auto& post:source.avatarPost)if(post.nativeInputs.completedSpatial())return &post.nativeInputs;
    for(const auto& post:source.materialSource.alphaPost)
        if(post.litInputs.nativeInputs.completedSpatial())return &post.litInputs.nativeInputs;
    return nullptr;
}

// Bound only newly packed native arrays and their metadata. Default cubes are
// borrowed leases; committed alignment and total driver residency are separate.
inline bool impostorCompletedProbePackedBytes(const NativeProbeOrdinaryResolution& source,std::uint64_t& bytes)
{
    bytes=0;
    constexpr std::uint64_t limit=32ull*1024*1024;
    std::uint64_t used=0;
    if(!source.ready() || source.elements.empty() || source.elements.size()>9)return false;
    const auto& rad=source.elements[0].publication.radiance;
    const auto format=rad.srv().Format;
    const std::uint64_t texel=format==DXGI_FORMAT_R16G16B16A16_FLOAT?8:
        (format==DXGI_FORMAT_R11G11B10_FLOAT || format==DXGI_FORMAT_R8G8B8A8_UNORM)?4:0;
    if(!texel || !rad.info().mipLevels || rad.info().mipLevels>16)return false;
    const auto add=[&](std::uint64_t count,std::uint64_t stride) {
        if(!stride || used>limit || count>(limit-used)/stride)return false;
        used+=count*stride;return true;
    };
    if(!add(source.selection.spatial.volumeBytes().size(),1) || !add(1,65536))return false;
    for(unsigned mip=0;mip<rad.info().mipLevels && source.elements.size()>1;++mip)
    {
        const auto side=std::uint64_t((std::max)(1u,rad.info().extent.width>>mip));
        if(!add(side*side*6,texel*(source.elements.size()-1)))return false;
    }
    if(!add(16u*16u*6u,texel*source.elements.size()))return false;
    bytes=used;return true;
}

// Resource owners defensively freeze witness metadata. Compare that copy by
// value while requiring the same immutable native artifact ownership.
inline bool impostorCompletedProbePublicationMatches(const ReflectionProbeNativeGeneration& actual,
    const ReflectionProbeNativeGeneration& expected)
{
    if(!actual.valid() || !expected.valid())return false;
    const auto& a=*actual.witness;const auto& b=*expected.witness;
    if(!(a.identity==b.identity) || !(a.config==b.config) || a.generation!=b.generation ||
        a.completedFence!=b.completedFence || !actual.radiance.matches(b.radiance) ||
        !actual.irradiance.matches(b.irradiance))return false;
    for(const auto pair:{std::make_pair(&a.radiance,&b.radiance),std::make_pair(&a.irradiance,&b.irradiance)})
        if(pair.first->owner().get()!=pair.second->owner().get() ||
            pair.first->owner().owner_before(pair.second->owner()) ||
            pair.second->owner().owner_before(pair.first->owner()))return false;
    for(std::size_t index=0;index<a.faces.size();++index)
    {
        const auto& left=a.faces[index];const auto& right=b.faces[index];
        const auto& x=left.observation;const auto& y=right.observation;
        if(left.resource!=right.resource || left.submittedFence!=right.submittedFence ||
            x.frame!=y.frame || x.camera!=y.camera || x.phase!=y.phase || x.face!=y.face ||
            x.extent.width!=y.extent.width || x.extent.height!=y.extent.height ||
            x.origin!=y.origin || x.view!=y.view || x.projection!=y.projection ||
            x.nearClip!=y.nearClip || x.farClip!=y.farClip || !(x.profile==y.profile))return false;
    }
    return true;
}

// The ordinary provider owns array packing; the independently sealed source
// binding grants impostor-camera use. Neither alone grants that permission.
inline bool impostorCompletedProbeResourcesMatch(const ImpostorModernSourceNativeInputs& binding,
    const std::shared_ptr<NativeOrdinaryProbeResources>& resources,ID3D12Device* device,
    Id frame,const TerrainPbrLightingSnapshot* lighting)
{
    if(!binding.completedSpatial() || !lighting || !binding.validFor(frame,*lighting) ||
        !nativeOrdinaryProbeLightingValid(resources,device,frame,lighting))return false;
    const auto& frozen=binding.completedResolution();
    if(!frozen || !frozen->ready() || frozen->device.Get()!=device ||
        frozen->selection.frame!=frame || resources->queue()!=frozen->queue.Get() ||
        resources->snapshot().volumeBytes()!=frozen->selection.spatial.volumeBytes() ||
        resources->snapshot().environmentTransform()!=frozen->selection.spatial.environmentTransform() ||
        resources->elements().size()!=frozen->elements.size() ||
        !resources->defaultInputs().matches(binding.metadata()))return false;
    for(std::size_t index=0;index<frozen->elements.size();++index)
    {
        const auto& actual=resources->elements()[index];const auto& expected=frozen->elements[index];
        if(actual.cubeIndex!=expected.cubeIndex || !(actual.expectedIdentity==expected.expectedIdentity) ||
            !impostorCompletedProbePublicationMatches(actual.publication,expected.publication) ||
            !actual.publication.radiance.matches(expected.publication.radiance.artifact()) ||
            !actual.publication.irradiance.matches(expected.publication.irradiance.artifact()))return false;
    }
    return true;
}
}
