// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_reflection_probe_update.h"
#include <d3d12.h>
#include <wrl/client.h>

namespace firedodo_native
{
// A retained native cube. Consumers create SRVs in their own descriptor heap
// and retain this lease through their submission fence. Only the GPU producer
// can mint a lease; an uploaded GL image cannot be relabelled through this API.
class ReflectionProbeNativeCube
{
public:
    ReflectionProbeNativeCube()=default;
    bool empty() const { return !mArtifact.valid() && !mResource && !mOwner; }
    bool valid() const
    {
        if(!mArtifact.valid() || !mResource || !mOwner || mOwner.get()!=mArtifact.owner().get()) return false;
        const auto& value=mArtifact.info();
        if(value.face || value.extent.width!=value.extent.height ||
            mSrv.ViewDimension!=D3D12_SRV_DIMENSION_TEXTURECUBE ||
            mSrv.Shader4ComponentMapping!=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING ||
            mSrv.TextureCube.MostDetailedMip || mSrv.TextureCube.MipLevels!=value.mipLevels ||
            mSrv.TextureCube.ResourceMinLODClamp!=0.f) return false;
        if(value.kind==ReflectionProbeArtifactKind::Irradiance ||
            value.kind==ReflectionProbeArtifactKind::ClearedIrradiance)
        {
            if((value.kind==ReflectionProbeArtifactKind::Irradiance?!value.generation:value.generation!=0) ||
                value.phase!=ReflectionProbeSourcePhase::Direct ||
                value.extent.width!=16 || value.mipLevels!=1) return false;
        }
        else if(value.kind==ReflectionProbeArtifactKind::Radiance ||
            value.kind==ReflectionProbeArtifactKind::ClearedRadiance)
        {
            ReflectionProbeUpdateConfig config; config.resolution=value.extent.width;
            if(!config.valid() || value.mipLevels!=config.radianceMipLevels() ||
                (value.kind==ReflectionProbeArtifactKind::Radiance &&
                    (!value.generation || value.phase!=ReflectionProbeSourcePhase::Bounce)) ||
                (value.kind==ReflectionProbeArtifactKind::ClearedRadiance &&
                    (value.generation || value.phase!=ReflectionProbeSourcePhase::Direct))) return false;
        }
        else return false;
        const auto desc=mResource->GetDesc();
        return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
            desc.Width==value.extent.width && desc.Height==value.extent.height &&
            desc.DepthOrArraySize==6 && desc.MipLevels==value.mipLevels &&
            desc.SampleDesc.Count==1 && desc.SampleDesc.Quality==0 &&
            !(desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) &&
            (desc.Format==DXGI_FORMAT_R11G11B10_FLOAT || desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM) &&
            mSrv.Format==desc.Format;
    }
    ID3D12Resource* resource() const { return valid()?mResource.Get():nullptr; }
    D3D12_SHADER_RESOURCE_VIEW_DESC srv() const { return mSrv; }
    // The same six slices can be read as the default element of an array.
    // This creates no image copy and preserves packed storage and cube rows.
    D3D12_SHADER_RESOURCE_VIEW_DESC arraySrv() const
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC result{};
        if(!valid()) return result;
        result.Format=mSrv.Format; result.Shader4ComponentMapping=mSrv.Shader4ComponentMapping;
        result.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
        result.TextureCubeArray.MipLevels=mSrv.TextureCube.MipLevels;
        result.TextureCubeArray.NumCubes=1;
        return result;
    }
    const ReflectionProbeArtifactInfo& info() const { return mArtifact.info(); }
    const ReflectionProbeNativeArtifact& artifact() const { return mArtifact; }
    bool matchesDevice(ID3D12Device* device) const
    {
        Microsoft::WRL::ComPtr<ID3D12Device> actual;
        if(!valid() || !device || FAILED(mResource->GetDevice(IID_PPV_ARGS(&actual))) || !actual) return false;
        if(device == actual.Get()) return true;
        Microsoft::WRL::ComPtr<IUnknown> expectedIdentity,actualIdentity;
        if(SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&expectedIdentity))) &&
           SUCCEEDED(actual.As(&actualIdentity)) &&
           expectedIdentity.Get()==actualIdentity.Get()) return true;
        if(FAILED(device->GetDeviceRemovedReason()) || FAILED(actual->GetDeviceRemovedReason())) return false;
        const LUID luidA = device->GetAdapterLuid();
        const LUID luidB = actual->GetAdapterLuid();
        return luidA.LowPart == luidB.LowPart && luidA.HighPart == luidB.HighPart;
    }
    bool aliases(ID3D12Resource* resource) const { return resource && resource==mResource.Get(); }
    bool matches(const ReflectionProbeNativeArtifact& value) const
    {
        if(!valid() || !value.valid() || value.owner().get()!=mOwner.get()) return false;
        const auto& a=info(); const auto& b=value.info();
        return a.identity==b.identity && a.generation==b.generation && a.resource==b.resource &&
            a.kind==b.kind && a.phase==b.phase && a.face==b.face && a.extent.width==b.extent.width &&
            a.extent.height==b.extent.height && a.mipLevels==b.mipLevels;
    }
private:
    friend class ReflectionProbeGpuProducer;
    friend class ReflectionProbeSourceBootstrapProducer;
    ReflectionProbeNativeArtifact mArtifact;
    Microsoft::WRL::ComPtr<ID3D12Resource> mResource;
    D3D12_SHADER_RESOURCE_VIEW_DESC mSrv{};
    std::shared_ptr<const void> mOwner;
};

// A neutral, source-only start state. It is never a twelve-face scene
// publication. Only the clear producer can mint this immutable paired proof,
// after its authoritative queue fence retires. Exact source-row mappings live
// in the registry; this neutral origin is not relabelled as those producers.
class ReflectionProbeNativeSourceBootstrap
{
    friend class ReflectionProbeSourceBootstrapProducer;
    ReflectionProbeUpdateIdentity mIdentity;
    ReflectionProbeUpdateConfig mConfig;
    Id mManagerEpoch=0,mSubmittedFence=0,mCompletedFence=0;
    ReflectionProbeNativeCube mRadiance,mIrradiance;
public:
    bool empty() const { return !mManagerEpoch && !mSubmittedFence && !mCompletedFence &&
        mRadiance.empty() && mIrradiance.empty(); }
    bool valid() const
    {
        const Id ids[]{mIdentity.backend,mIdentity.provider,mIdentity.epoch,mIdentity.defaultProbe,
            mIdentity.queue,mIdentity.fence,mManagerEpoch,mSubmittedFence,mCompletedFence};
        for(Id id:ids)if(!id || id==invalidCompletion)return false;
        if(!mConfig.valid() || !mConfig.probeLevel ||
            mConfig.sourceDomain!=ReflectionProbeSourceDomain::BoundedEnvironmentGeometry ||
            mCompletedFence<mSubmittedFence || !mRadiance.valid() || !mIrradiance.valid())return false;
        const auto& rad=mRadiance.info();const auto& irr=mIrradiance.info();
        return rad.identity==mIdentity && irr.identity==mIdentity && !rad.generation && !irr.generation &&
            rad.kind==ReflectionProbeArtifactKind::ClearedRadiance &&
            irr.kind==ReflectionProbeArtifactKind::ClearedIrradiance &&
            rad.extent.width==mConfig.resolution && rad.extent.height==mConfig.resolution &&
            rad.mipLevels==mConfig.radianceMipLevels() && irr.extent.width==16 && irr.extent.height==16 &&
            irr.mipLevels==1 && rad.resource!=irr.resource && mRadiance.resource()!=mIrradiance.resource() &&
            mRadiance.srv().Format==mIrradiance.srv().Format;
    }
    const ReflectionProbeUpdateIdentity& identity() const {return mIdentity;}
    const ReflectionProbeUpdateConfig& config() const {return mConfig;}
    Id managerEpoch() const {return mManagerEpoch;}
    Id submittedFence() const {return mSubmittedFence;}
    Id completedFence() const {return mCompletedFence;}
    const ReflectionProbeNativeCube& radiance() const {return mRadiance;}
    const ReflectionProbeNativeCube& irradiance() const {return mIrradiance;}
    bool same(const ReflectionProbeNativeSourceBootstrap& other) const
    {
        return valid() && other.valid() && mIdentity==other.mIdentity && mConfig==other.mConfig &&
            mManagerEpoch==other.mManagerEpoch && mSubmittedFence==other.mSubmittedFence &&
            mCompletedFence==other.mCompletedFence && mRadiance.matches(other.mRadiance.artifact()) &&
            mIrradiance.matches(other.mIrradiance.artifact());
    }
};

struct ReflectionProbeGpuSourceInputs
{
    ReflectionProbeNativeCube radiance,irradiance;
    float radianceScale=0,irradianceScale=0;
    bool valid() const
    {
        if(!radiance.valid() ||
            (radiance.info().kind!=ReflectionProbeArtifactKind::Radiance &&
                radiance.info().kind!=ReflectionProbeArtifactKind::ClearedRadiance) ||
            !std::isfinite(radianceScale) || radianceScale<0 || radianceScale>64 ||
            !std::isfinite(irradianceScale) || irradianceScale<0 || irradianceScale>64) return false;
        if(irradiance.empty()) return irradianceScale==0;
        const bool cleared=irradiance.info().kind==ReflectionProbeArtifactKind::ClearedIrradiance;
        return irradiance.valid() &&
            (irradiance.info().kind==ReflectionProbeArtifactKind::Irradiance ||
                (cleared && radiance.info().kind==ReflectionProbeArtifactKind::ClearedRadiance &&
                    !radiance.info().generation && !irradiance.info().generation)) &&
            irradiance.info().identity==radiance.info().identity &&
            irradiance.info().resource!=radiance.info().resource &&
            irradiance.resource()!=radiance.resource() && irradiance.srv().Format==radiance.srv().Format;
    }
    bool matchesDevice(ID3D12Device* device) const
    { return valid() && radiance.matchesDevice(device) && (irradiance.empty() || irradiance.matchesDevice(device)); }
    bool matchesIdentity(const ReflectionProbeUpdateIdentity& identity) const
    { return valid() && radiance.info().identity==identity; }
    bool aliases(ID3D12Resource* resource) const
    { return radiance.aliases(resource) || irradiance.aliases(resource); }
    ReflectionProbeSourceInputs metadata() const
    {
        ReflectionProbeSourceInputs result;
        result.radiance=radiance.artifact(); result.irradiance=irradiance.artifact();
        result.radianceScale=radianceScale; result.irradianceScale=irradianceScale;
        result.ready=valid(); return result;
    }
    bool matches(const ReflectionProbeSourceInputs& value) const
    {
        return valid() && value.ready && radianceScale==value.radianceScale &&
            irradianceScale==value.irradianceScale && radiance.matches(value.radiance) &&
            (irradiance.empty()? !value.irradiance.valid():irradiance.matches(value.irradiance));
    }
};
}
