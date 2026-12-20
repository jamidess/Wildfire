// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_spatial_probe_resources.h"

namespace firedodo_native
{
// Source feedback may sample an independently certified environment or PBR
// publication of the same storage profile. This does not re-label that
// publication's domain and is deliberately separate from the ordinary bank's
// strict, complete-generation configuration equality.
inline bool reflectionProbeSourceStorageCompatible(const ReflectionProbeUpdateConfig& source,
    const ReflectionProbeUpdateConfig& publication)
{
    return source.valid() && publication.valid() && source.resolution==publication.resolution &&
        source.probeLevel==publication.probeLevel && source.shadows==publication.shadows;
}

inline bool reflectionProbeSourceBootstrapCompatible(const ReflectionProbeNativeSourceBootstrap& bootstrap,
    ID3D12Device* device,Id queue,Id backend,Id provider,Id managerEpoch,
    const ReflectionProbeUpdateConfig& config)
{
    if(!bootstrap.valid() || !managerEpoch || managerEpoch==invalidCompletion ||
        bootstrap.managerEpoch()!=managerEpoch || !reflectionProbeSourceStorageCompatible(config,bootstrap.config()) ||
        bootstrap.identity().queue!=queue || bootstrap.identity().backend!=backend ||
        bootstrap.identity().provider!=provider || !bootstrap.radiance().matchesDevice(device) ||
        !bootstrap.irradiance().matchesDevice(device))return false;
    return bootstrap.radiance().srv().Format==bootstrap.irradiance().srv().Format;
}

// Distinct from the ordinary complete-generation bank. Source feedback uses
// the updating producer's prior radiance and, in Bounce, its fresh direct
// irradiance. Other probes retain complete publications or explicitly typed,
// retired neutral clear pairs. Neither source-only role is a publication.
class NativeSourceSpatialProbeResources : public std::enable_shared_from_this<NativeSourceSpatialProbeResources>
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    using Ordinary=NativeSpatialProbeResources;
    Com<IUnknown> mDevice,mQueue,mList;
    Com<ID3D12Resource> mLocalRadiance,mIrradiance,mVolume;
    Com<ID3D12DescriptorHeap> mClearViews;
    SpatialProbeVolumeSnapshot mSnapshot;
    std::vector<NativeSpatialProbeElement> mElements;
    ReflectionProbeGpuSourceInputs mUpdating,mDefaults;
    ReflectionProbeUpdateConfig mConfig;
    std::size_t mUpdatingIndex=0;
    D3D12_SHADER_RESOURCE_VIEW_DESC mDefaultSrv{},mLocalSrv{},mIrradianceSrv{},mVolumeSrv{};
    bool mRecorded=false;

    const ReflectionProbeNativeCube& radiance(std::size_t index) const
    { return index==mUpdatingIndex?mUpdating.radiance:(mElements[index].sourceBootstrap.empty()?
        mElements[index].publication.radiance:mElements[index].sourceBootstrap.radiance()); }
    const ReflectionProbeNativeCube& irradiance(std::size_t index) const
    { return index==mUpdatingIndex?mUpdating.irradiance:(mElements[index].sourceBootstrap.empty()?
        mElements[index].publication.irradiance:mElements[index].sourceBootstrap.irradiance()); }
public:
    NativeSourceSpatialProbeResources()=default;
    NativeSourceSpatialProbeResources(const NativeSourceSpatialProbeResources&)=delete;
    NativeSourceSpatialProbeResources& operator=(const NativeSourceSpatialProbeResources&)=delete;
    bool ready() const { return mDevice && mQueue && mIrradiance && mVolume && !mElements.empty(); }

    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,
        const SpatialProbeVolumeSnapshot& snapshot,const std::vector<NativeSpatialProbeElement>& elements,
        std::uint32_t updatingCube,Id generation,ReflectionProbeSourcePhase phase,
        const ReflectionProbeGpuSourceInputs& updating,const ReflectionProbeUpdateConfig& config,Id managerEpoch=0)
    {
        if(ready()) return E_UNEXPECTED;
        if(!device || !queue || queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            !snapshot.ready() || updatingCube>=snapshot.volume().arrayCubes() || !config.valid() || !config.probeLevel ||
            config.probeLevel!=snapshot.probeLevel() || elements.size()!=snapshot.cubeIndices().size() ||
            elements.empty() || !generation || generation==invalidCompletion ||
            !updating.matchesDevice(device) ||
            (phase!=ReflectionProbeSourcePhase::Direct && phase!=ReflectionProbeSourcePhase::Bounce)) return E_INVALIDARG;
        Com<IUnknown> deviceIdentity,queueIdentity; Com<ID3D12Device> queueDevice;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&deviceIdentity)); if(FAILED(hr)) return hr;
        hr=queue->QueryInterface(IID_PPV_ARGS(&queueIdentity)); if(FAILED(hr)) return hr;
        hr=queue->GetDevice(IID_PPV_ARGS(&queueDevice)); if(FAILED(hr)) return hr;
        if(!Ordinary::sameD3D12Device(device,queueDevice.Get())) return E_INVALIDARG;
        const auto queueToken=Ordinary::identity(queue);
        const auto& current=updating.radiance.info();
        if(current.identity.queue!=queueToken || current.generation>=generation ||
            current.extent.width!=config.resolution || current.extent.height!=config.resolution ||
            current.mipLevels!=config.radianceMipLevels()) return E_INVALIDARG;
        if(phase==ReflectionProbeSourcePhase::Direct)
        {
            if(updating.irradianceScale!=0 || updating.radianceScale>.5f ||
                (!updating.irradiance.empty() && updating.irradiance.info().generation!=current.generation)) return E_INVALIDARG;
        }
        else if(updating.irradiance.empty() || updating.irradiance.info().generation!=generation ||
            updating.irradianceScale!=updating.radianceScale || updating.radianceScale>1.f) return E_INVALIDARG;
        const auto format=updating.radiance.srv().Format;
        std::size_t updatingIndex=elements.size();
        std::vector<std::pair<Id,ReflectionProbeNativeSourceBootstrap>> resources;
        for(std::size_t index=0;index<elements.size();++index)
        {
            const auto& element=elements[index];
            if(element.cubeIndex!=snapshot.cubeIndices()[index]) return E_INVALIDARG;
            const bool bootstrap=!element.sourceBootstrap.empty();
            if(bootstrap)
            {
                if(element.cubeIndex==updatingCube || !(element.expectedIdentity==ReflectionProbeUpdateIdentity{}) ||
                    element.publication.witness || !element.publication.radiance.empty() || !element.publication.irradiance.empty() ||
                    !reflectionProbeSourceBootstrapCompatible(element.sourceBootstrap,device,queueToken,
                        current.identity.backend,current.identity.provider,managerEpoch,config))return E_INVALIDARG;
            }
            else if(!Ordinary::completeIdentity(element.expectedIdentity) ||
                element.expectedIdentity.backend!=current.identity.backend ||
                element.expectedIdentity.provider!=current.identity.provider ||
                (element.expectedIdentity.defaultProbe==current.identity.defaultProbe && element.cubeIndex!=updatingCube))return E_INVALIDARG;
            for(std::size_t prior=0;prior<index;++prior)
                if(elements[prior].cubeIndex==element.cubeIndex || (!bootstrap && elements[prior].sourceBootstrap.empty() &&
                    elements[prior].expectedIdentity.defaultProbe==element.expectedIdentity.defaultProbe))return E_INVALIDARG;
            const ReflectionProbeNativeCube* rad=nullptr; const ReflectionProbeNativeCube* irr=nullptr;
            if(element.cubeIndex==updatingCube)
            {
                if(updatingIndex!=elements.size() || !(element.expectedIdentity==current.identity)) return E_INVALIDARG;
                updatingIndex=index; rad=&updating.radiance; irr=&updating.irradiance;
                // If a prior publication is retained, it must be exactly the
                // producer's prior pair. Fresh bounce IR is a different lease.
                if(element.publication.witness &&
                    (!Ordinary::validPublication(element,device,config,queueToken) ||
                    !element.publication.radiance.matches(updating.radiance.artifact()))) return E_INVALIDARG;
            }
            else if(bootstrap)
            {rad=&element.sourceBootstrap.radiance();irr=&element.sourceBootstrap.irradiance();}
            else
            {
                if(!element.publication.witness ||
                    !reflectionProbeSourceStorageCompatible(config,element.publication.witness->config) ||
                    !Ordinary::validPublication(element,device,element.publication.witness->config,queueToken)) return E_INVALIDARG;
                rad=&element.publication.radiance; irr=&element.publication.irradiance;
            }
            if(rad->srv().Format!=format || (!irr->empty() && irr->srv().Format!=format)) return E_INVALIDARG;
            for(const auto* cube:{rad,irr}) if(!cube->empty())
            {
                const auto resource=Ordinary::identity(cube->resource());
                for(const auto& prior:resources)if(resource==prior.first &&
                    (element.sourceBootstrap.empty() || prior.second.empty() || !element.sourceBootstrap.same(prior.second)))
                    return E_INVALIDARG;
                resources.emplace_back(resource,element.sourceBootstrap);
            }
        }
        // elements.size() is the intentional no-self-row sentinel. Newly
        // updating/incomplete stock probes need not appear in their source
        // UBO; all retained rows still name exactly the captured selector.
        // Actual source UBO scales are retained, not replaced by an inferred
        // ordinary bank. The manager uses one phase/reset radiance multiplier
        // for every row and per-probe ambiance times the irradiance multiplier.
        for(const auto& influence:snapshot.volume().influences())
            if(influence.parameters[1]!=updating.radianceScale || influence.parameters[2]>1.f ||
                (updating.irradianceScale==0?influence.parameters[0]!=0:
                    influence.parameters[0]>64.f*updating.irradianceScale)) return E_INVALIDARG;
        auto retained=elements;
        Com<ID3D12Resource> local,irradianceArray,volume;
        const UINT count=static_cast<UINT>(elements.size());
        if(count>1)
        {
            hr=Ordinary::arrayTexture(device,updating.radiance,count-1,local); if(FAILED(hr)) return hr;
        }
        // The first direct source may have no prior irradiance. Only when
        // selected, its actual compact slot is explicitly GPU-cleared and has
        // zero observed contribution; no absent slot is allocated or cleared.
        // Such a clear is never exposed as a completed irradiance artifact.
        D3D12_RESOURCE_DESC ir{}; ir.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        ir.Width=ir.Height=16; ir.DepthOrArraySize=static_cast<UINT16>(count*6); ir.MipLevels=1;
        ir.Format=format; ir.SampleDesc.Count=1; ir.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_CLEAR_VALUE clear{}; clear.Format=format; clear.Color[3]=format==DXGI_FORMAT_R8G8B8A8_UNORM?1.f:0.f;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&ir,D3D12_RESOURCE_STATE_COPY_DEST,
            &clear,IID_PPV_ARGS(&irradianceArray)); if(FAILED(hr)) return hr;
        Com<ID3D12DescriptorHeap> clearViews;
        if(updatingIndex<elements.size() && updating.irradiance.empty())
        {
            D3D12_DESCRIPTOR_HEAP_DESC views{}; views.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; views.NumDescriptors=6;
            hr=device->CreateDescriptorHeap(&views,IID_PPV_ARGS(&clearViews)); if(FAILED(hr)) return hr;
            auto handle=clearViews->GetCPUDescriptorHandleForHeapStart();
            const auto stride=device->GetDescriptorHandleIncrementSize(views.Type);
            for(UINT face=0;face<6;++face)
            {
                D3D12_RENDER_TARGET_VIEW_DESC view{}; view.Format=format;
                view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
                view.Texture2DArray.FirstArraySlice=static_cast<UINT>(updatingIndex)*6+face; view.Texture2DArray.ArraySize=1;
                device->CreateRenderTargetView(irradianceArray.Get(),&view,handle); handle.ptr+=stride;
            }
        }
        D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width=SpatialProbeVolumeSnapshot::byteSize; buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;
        buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,IID_PPV_ARGS(&volume)); if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE noRead{0,0};
        hr=volume->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,snapshot.volumeBytes().data(),snapshot.volumeBytes().size());
        const D3D12_RANGE written{0,snapshot.volumeBytes().size()}; volume->Unmap(0,&written);
        mSnapshot=snapshot; mElements=std::move(retained); mUpdating=updating; mUpdatingIndex=updatingIndex;
        mConfig=config; mDevice=std::move(deviceIdentity); mQueue=std::move(queueIdentity);
        mLocalRadiance=std::move(local); mIrradiance=std::move(irradianceArray); mVolume=std::move(volume);
        mClearViews=std::move(clearViews);
        mDefaults.radiance=radiance(0); mDefaults.irradiance=irradiance(0);
        mDefaults.radianceScale=mSnapshot.volume().influences()[0].parameters[1];
        mDefaults.irradianceScale=mSnapshot.volume().influences()[0].parameters[0];
        mDefaultSrv=mDefaults.radiance.srv(); mLocalSrv=mDefaults.radiance.arraySrv();
        mLocalSrv.TextureCubeArray.NumCubes=count>1?count-1:1;
        mIrradianceSrv=mLocalSrv; mIrradianceSrv.TextureCubeArray.NumCubes=count;
        mIrradianceSrv.TextureCubeArray.MipLevels=1;
        // Irradiance has its own fixed resolution but shares packed format.
        mVolumeSrv.Format=DXGI_FORMAT_R32_TYPELESS;
        mVolumeSrv.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
        mVolumeSrv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        mVolumeSrv.Buffer.NumElements=SpatialProbeVolumeSnapshot::byteSize/4;
        mVolumeSrv.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW;
        return S_OK;
    }

    bool record(ID3D12GraphicsCommandList* list,ID3D12CommandQueue* queue)
    {
        if(!ready() || mRecorded || !list || !queue || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            Ordinary::identity(queue)!=static_cast<Id>(reinterpret_cast<std::uintptr_t>(mQueue.Get()))) return false;
        Com<ID3D12Device> listDevice,ownerDevice;
        if(FAILED(list->GetDevice(IID_PPV_ARGS(&listDevice))) ||
            FAILED(mDevice.As(&ownerDevice)) ||
            !Ordinary::sameD3D12Device(listDevice.Get(),ownerDevice.Get())) return false;
        Com<IUnknown> identity; if(FAILED(list->QueryInterface(IID_PPV_ARGS(&identity)))) return false;
        mRecorded=true; mList=std::move(identity);
        if(mClearViews)
        {
            Ordinary::transition(list,mIrradiance.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_RENDER_TARGET);
            auto handle=mClearViews->GetCPUDescriptorHandleForHeapStart();
            Com<ID3D12Device> device; if(FAILED(list->GetDevice(IID_PPV_ARGS(&device)))) return false;
            const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            const float clear[4]{0,0,0,mIrradiance->GetDesc().Format==DXGI_FORMAT_R8G8B8A8_UNORM?1.f:0.f};
            for(unsigned face=0;face<6;++face) { list->ClearRenderTargetView(handle,clear,0,nullptr); handle.ptr+=stride; }
            Ordinary::transition(list,mIrradiance.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST);
        }
        for(UINT index=0;index<static_cast<UINT>(mElements.size());++index)
        {
            if(index) Ordinary::copyCube(list,radiance(index),mLocalRadiance.Get(),index-1);
            if(!irradiance(index).empty()) Ordinary::copyCube(list,irradiance(index),mIrradiance.Get(),index);
        }
        if(mLocalRadiance) Ordinary::transition(list,mLocalRadiance.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        Ordinary::transition(list,mIrradiance.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        return true;
    }

    std::shared_ptr<const NativeSpatialProbeBinding> binding() const
    {
        const auto self=weak_from_this().lock();
        if(!self || !mRecorded || !mDefaults.valid()) return {};
        auto value=std::shared_ptr<NativeSpatialProbeBinding>(new NativeSpatialProbeBinding());
        if(!value->install(mSnapshot,mDefaults,float(mConfig.radianceMipLevels()-1),self,
            mDefaults.radiance.resource(),mLocalRadiance.Get(),mIrradiance.Get(),mVolume.Get(),
            mDefaultSrv,mLocalSrv,mIrradianceSrv,mVolumeSrv,mList.Get(),
            NativeSpatialProbeBindingRole::SourceFeedback)) return {};
        return value;
    }
};
}
