// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_spatial_probe.h"
#include "firedodo_native_reflection_probe_producer.h"
#include "firedodo_native_probe_ordinary.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

namespace firedodo_native
{
class NativeSpatialProbeResources;
class NativeSourceSpatialProbeResources;
enum class NativeSpatialProbeBindingRole { Invalid,Ordinary,SourceFeedback };

// An immutable consumer view minted only by a validated ordinary bank or the
// explicit source-feedback bank. It keeps their native resources and source
// leases alive, and only admits the caller list on which that bank was packed.
// CPU image providers cannot construct or populate this alternative binding.
class NativeSpatialProbeBinding
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    friend class NativeSpatialProbeResources;
    friend class NativeSourceSpatialProbeResources;
    SpatialProbeVolumeSnapshot mSnapshot;
    ReflectionProbeGpuSourceInputs mDefaults;
    std::shared_ptr<const void> mOwner;
    Com<IUnknown> mRecordedList;
    std::array<Com<ID3D12Resource>,4> mResources;
    std::array<D3D12_SHADER_RESOURCE_VIEW_DESC,4> mSrvs{};
    float mMaxLod=0;
    std::uint64_t mMetadataHash=0;
    NativeSpatialProbeBindingRole mRole=NativeSpatialProbeBindingRole::Invalid;

    NativeSpatialProbeBinding()=default;
    static bool sameIdentity(IUnknown* left,IUnknown* right)
    {
        Com<IUnknown> a,b;
        return left && right && SUCCEEDED(left->QueryInterface(IID_PPV_ARGS(&a))) &&
            SUCCEEDED(right->QueryInterface(IID_PPV_ARGS(&b))) && a.Get()==b.Get();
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
    static std::uint64_t hash(const SpatialProbeVolumeSnapshot& snapshot)
    {
        std::uint64_t result=14695981039346656037ull;
        const auto append=[&](const void* data,std::size_t bytes) {
            const auto* values=static_cast<const std::uint8_t*>(data);
            for(std::size_t index=0;index<bytes;++index)
                { result^=values[index]; result*=1099511628211ull; }
        };
        const Id frame=snapshot.frame(),revision=snapshot.revision();
        const auto level=snapshot.probeLevel();
        append(&frame,sizeof(frame)); append(&revision,sizeof(revision)); append(&level,sizeof(level));
        append(snapshot.environmentTransform().data(),sizeof(snapshot.environmentTransform()));
        append(snapshot.cubeIndices().data(),snapshot.cubeIndices().size()*sizeof(std::uint32_t));
        append(snapshot.volumeBytes().data(),snapshot.volumeBytes().size());
        return result;
    }
    static bool metadataMatches(ID3D12Resource* resource,const SpatialProbeVolumeSnapshot& snapshot)
    {
        if(!resource || !snapshot.ready()) return false;
        const auto desc=resource->GetDesc();
        D3D12_HEAP_PROPERTIES heap{}; D3D12_HEAP_FLAGS flags{};
        if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER ||
            desc.Width!=snapshot.volumeBytes().size() ||
            FAILED(resource->GetHeapProperties(&heap,&flags)) || heap.Type!=D3D12_HEAP_TYPE_UPLOAD)
            return false;
        void* data=nullptr; const D3D12_RANGE read{0,snapshot.volumeBytes().size()};
        if(FAILED(resource->Map(0,&read,&data)) || !data) return false;
        const bool same=std::memcmp(data,snapshot.volumeBytes().data(),snapshot.volumeBytes().size())==0;
        const D3D12_RANGE noWrite{0,0}; resource->Unmap(0,&noWrite); return same;
    }
    bool install(const SpatialProbeVolumeSnapshot& snapshot,
        const ReflectionProbeGpuSourceInputs& defaults,float maxLod,std::shared_ptr<const void> owner,
        ID3D12Resource* defaultRadiance,ID3D12Resource* localRadiance,ID3D12Resource* irradiance,
        ID3D12Resource* volume,const D3D12_SHADER_RESOURCE_VIEW_DESC& defaultSrv,
        const D3D12_SHADER_RESOURCE_VIEW_DESC& localSrv,const D3D12_SHADER_RESOURCE_VIEW_DESC& irradianceSrv,
        const D3D12_SHADER_RESOURCE_VIEW_DESC& volumeSrv,IUnknown* recordedListIdentity,
        NativeSpatialProbeBindingRole role)
    {
        if(mOwner || !owner || !recordedListIdentity || !snapshot.ready() ||
            (role!=NativeSpatialProbeBindingRole::Ordinary && role!=NativeSpatialProbeBindingRole::SourceFeedback) ||
            !defaults.valid() || !std::isfinite(maxLod) ||
            maxLod!=static_cast<float>(defaults.radiance.info().mipLevels-1) ||
            defaultRadiance!=defaults.radiance.resource() || !metadataMatches(volume,snapshot)) return false;
        const auto& influence=snapshot.volume().influences()[0];
        if(influence.parameters[0]!=defaults.irradianceScale ||
            influence.parameters[1]!=defaults.radianceScale) return false;
        const auto count=snapshot.cubeIndices().size();
        if((count>1)!=static_cast<bool>(localRadiance)) return false;
        if(!irradiance) for(const auto& row:snapshot.volume().influences())
            if(row.parameters[0]!=0.f) return false;
        Com<ID3D12Device> device; Com<ID3D12GraphicsCommandList> list;
        if(FAILED(defaultRadiance->GetDevice(IID_PPV_ARGS(&device))) ||
            !defaults.matchesDevice(device.Get()) ||
            FAILED(recordedListIdentity->QueryInterface(IID_PPV_ARGS(&list))) ||
            list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return false;
        Com<ID3D12Device> listDevice;
        if(FAILED(list->GetDevice(IID_PPV_ARGS(&listDevice))) || !sameD3D12Device(device.Get(),listDevice.Get()))
            return false;
        ID3D12Resource* resources[]{defaultRadiance,localRadiance,irradiance,volume};
        const D3D12_SHADER_RESOURCE_VIEW_DESC views[]{defaultSrv,localSrv,irradianceSrv,volumeSrv};
        const auto format=defaults.radiance.srv().Format;
        for(unsigned index=0;index<4;++index)
        {
            const auto& view=views[index];
            if(view.Shader4ComponentMapping!=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING) return false;
            if(index==3)
            {
                if(view.Format!=DXGI_FORMAT_R32_TYPELESS || view.ViewDimension!=D3D12_SRV_DIMENSION_BUFFER ||
                    view.Buffer.FirstElement || view.Buffer.NumElements!=SpatialProbeVolumeSnapshot::byteSize/4 ||
                    view.Buffer.StructureByteStride || view.Buffer.Flags!=D3D12_BUFFER_SRV_FLAG_RAW) return false;
            }
            else
            {
                const UINT mips=index==2?1:defaults.radiance.info().mipLevels;
                if(view.Format!=format || view.ViewDimension!=(index==0?
                    D3D12_SRV_DIMENSION_TEXTURECUBE:D3D12_SRV_DIMENSION_TEXTURECUBEARRAY)) return false;
                if(index==0)
                {
                    if(view.TextureCube.MostDetailedMip || view.TextureCube.MipLevels!=mips ||
                        view.TextureCube.ResourceMinLODClamp!=0.f) return false;
                }
                else if(view.TextureCubeArray.MostDetailedMip || view.TextureCubeArray.MipLevels!=mips ||
                    view.TextureCubeArray.First2DArrayFace || view.TextureCubeArray.ResourceMinLODClamp!=0.f ||
                    view.TextureCubeArray.NumCubes!=(index==2?count:(count>1?count-1:1))) return false;
                if(resources[index])
                {
                    const auto desc=resources[index]->GetDesc();
                    const UINT size=index==2?16:defaults.radiance.info().extent.width;
                    const UINT cubes=index==0?1:(index==2?static_cast<UINT>(count):static_cast<UINT>(count-1));
                    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width!=size || desc.Height!=size ||
                        desc.DepthOrArraySize!=cubes*6 || desc.MipLevels!=mips || desc.Format!=format ||
                        desc.SampleDesc.Count!=1 || desc.SampleDesc.Quality) return false;
                }
            }
            if(resources[index])
            {
                Com<ID3D12Device> actual;
                if(FAILED(resources[index]->GetDevice(IID_PPV_ARGS(&actual))) || !sameD3D12Device(device.Get(),actual.Get()))
                    return false;
                for(unsigned prior=0;prior<index;++prior)
                    if(resources[prior] && sameIdentity(resources[prior],resources[index])) return false;
            }
        }
        // Every fallible snapshot allocation precedes committing this view.
        auto retainedSnapshot=snapshot;
        mSnapshot=std::move(retainedSnapshot); mDefaults=defaults; mMaxLod=maxLod;
        mMetadataHash=hash(mSnapshot); mOwner=std::move(owner); mRecordedList=recordedListIdentity; mRole=role;
        for(unsigned index=0;index<4;++index) { mResources[index]=resources[index]; mSrvs[index]=views[index]; }
        return true;
    }
public:
    ~NativeSpatialProbeBinding()=default;
    NativeSpatialProbeBinding(const NativeSpatialProbeBinding&)=delete;
    NativeSpatialProbeBinding& operator=(const NativeSpatialProbeBinding&)=delete;
    const SpatialProbeVolumeSnapshot& snapshot() const { return mSnapshot; }
    const ReflectionProbeGpuSourceInputs& defaultInputs() const { return mDefaults; }
    NativeSpatialProbeBindingRole role() const { return mRole; }
    bool ordinary() const { return mRole==NativeSpatialProbeBindingRole::Ordinary; }
    bool sourceFeedback() const { return mRole==NativeSpatialProbeBindingRole::SourceFeedback; }
    float maxProbeLod() const { return mMaxLod; }
    std::uint64_t metadataHash() const { return mMetadataHash; }
    ID3D12Resource* defaultRadiance() const { return mResources[0].Get(); }
    ID3D12Resource* localRadiance() const { return mResources[1].Get(); }
    ID3D12Resource* irradiance() const { return mResources[2].Get(); }
    ID3D12Resource* volume() const { return mResources[3].Get(); }
    const D3D12_SHADER_RESOURCE_VIEW_DESC& defaultRadianceSrv() const { return mSrvs[0]; }
    const D3D12_SHADER_RESOURCE_VIEW_DESC& localRadianceSrv() const { return mSrvs[1]; }
    const D3D12_SHADER_RESOURCE_VIEW_DESC& irradianceSrv() const { return mSrvs[2]; }
    const D3D12_SHADER_RESOURCE_VIEW_DESC& volumeSrv() const { return mSrvs[3]; }
    bool aliases(ID3D12Resource* resource) const
    {
        if(!resource) return false;
        if(mDefaults.aliases(resource)) return true;
        for(const auto& value:mResources) if(value && sameIdentity(value.Get(),resource)) return true;
        return false;
    }
    bool validFor(ID3D12Device* device,ID3D12GraphicsCommandList* list,Id frame) const
    {
        if(!mOwner || mRole==NativeSpatialProbeBindingRole::Invalid || !mSnapshot.validFor(frame) || hash(mSnapshot)!=mMetadataHash ||
            !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            !sameIdentity(list,mRecordedList.Get()) || !mDefaults.matchesDevice(device) ||
            !metadataMatches(volume(),mSnapshot)) return false;
        Com<ID3D12Device> actual;
        return SUCCEEDED(list->GetDevice(IID_PPV_ARGS(&actual))) && sameD3D12Device(device,actual.Get());
    }
};

struct NativeSpatialProbeElement
{
    std::uint32_t cubeIndex=0;
    ReflectionProbeUpdateIdentity expectedIdentity;
    ReflectionProbeNativeGeneration publication;
    // Source-only neutral initialization, never a scene publication or an
    // invented producer identity for this manager row. Ordinary banks reject it.
    ReflectionProbeNativeSourceBootstrap sourceBootstrap;
};

// A native-only consumer bank. Only completed publications are input: the
// caller remains responsible for admitting the current manager/selection
// scope. This owner retains every publication and native cube lease, including
// the directly bound default radiance. The caller retains this owner through
// its consumer submission fence. There is no private queue, submission or wait.
class NativeSpatialProbeResources:public std::enable_shared_from_this<NativeSpatialProbeResources>
{
    friend class NativeSourceSpatialProbeResources;
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice,mQueue;
    Com<ID3D12Resource> mLocalRadiance,mIrradiance,mVolume;
    std::vector<NativeSpatialProbeElement> mElements;
    D3D12_SHADER_RESOURCE_VIEW_DESC mDefaultRadianceSrv{},mLocalRadianceSrv{};
    D3D12_SHADER_RESOURCE_VIEW_DESC mIrradianceSrv{},mVolumeSrv{};
    bool mRecorded=false;
    bool mMixedOrdinary=false;
    SpatialProbeVolumeSnapshot mSnapshot;
    ProbeOrdinarySelectionObservation mMixedSelection;
    Com<IUnknown> mRecordedList;

    static Id identity(IUnknown* object)
    {
        Com<IUnknown> actual;
        return object && SUCCEEDED(object->QueryInterface(IID_PPV_ARGS(&actual))) ?
            static_cast<Id>(reinterpret_cast<std::uintptr_t>(actual.Get())) : 0;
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
        for(Id field:fields) if(!field || field==invalidCompletion) return false;
        return true;
    }
    static bool validPublication(const NativeSpatialProbeElement& element,ID3D12Device* device,
        const ReflectionProbeUpdateConfig& config,Id queue)
    {
        const auto& expected=element.expectedIdentity;
        const auto& publication=element.publication;
        if(!element.sourceBootstrap.empty() || !completeIdentity(expected) || expected.queue!=queue || !publication.valid() ||
            !(publication.witness->identity==expected) || !publication.witness->config.valid() ||
            !(publication.witness->config==config) || !publication.witness->generation ||
            publication.witness->generation==invalidCompletion || !publication.witness->completedFence ||
            publication.witness->completedFence==invalidCompletion ||
            !publication.radiance.matchesDevice(device) || !publication.irradiance.matchesDevice(device) ||
            !publication.radiance.matches(publication.witness->radiance) ||
            !publication.irradiance.matches(publication.witness->irradiance)) return false;
        Id previousFence=0;
        for(std::size_t index=0;index<publication.witness->faces.size();++index)
        {
            const auto& face=publication.witness->faces[index];
            if(!face.resource || face.resource==invalidCompletion ||
                face.submittedFence<=previousFence ||
                face.submittedFence>publication.witness->completedFence ||
                !face.observation.frame || !face.observation.camera ||
                face.observation.face!=index%6 || face.observation.phase!=(index<6?
                    ReflectionProbeSourcePhase::Direct:ReflectionProbeSourcePhase::Bounce)) return false;
            previousFence=face.submittedFence;
        }
        const auto& radiance=publication.radiance.info();
        const auto& irradiance=publication.irradiance.info();
        const auto& radianceOwner=publication.witness->radiance.owner();
        const auto& irradianceOwner=publication.witness->irradiance.owner();
        return radiance.identity==expected && irradiance.identity==expected &&
            radiance.generation==publication.witness->generation &&
            irradiance.generation==publication.witness->generation &&
            radiance.kind==ReflectionProbeArtifactKind::Radiance &&
            radiance.phase==ReflectionProbeSourcePhase::Bounce &&
            irradiance.kind==ReflectionProbeArtifactKind::Irradiance &&
            irradiance.phase==ReflectionProbeSourcePhase::Direct && !radiance.face && !irradiance.face &&
            radiance.extent.width==config.resolution && radiance.extent.height==config.resolution &&
            radiance.mipLevels==config.radianceMipLevels() &&
            irradiance.extent.width==16 && irradiance.extent.height==16 && irradiance.mipLevels==1 &&
            radiance.resource!=irradiance.resource && radianceOwner.get()!=irradianceOwner.get() &&
            (radianceOwner.owner_before(irradianceOwner) || irradianceOwner.owner_before(radianceOwner)) &&
            publication.radiance.srv().Format==publication.irradiance.srv().Format;
    }
    static HRESULT arrayTexture(ID3D12Device* device,const ReflectionProbeNativeCube& first,
        UINT cubes,Com<ID3D12Resource>& result)
    {
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=first.info().extent.width; desc.Height=first.info().extent.height;
        desc.DepthOrArraySize=static_cast<UINT16>(cubes*6);
        desc.MipLevels=static_cast<UINT16>(first.info().mipLevels);
        desc.Format=first.srv().Format; desc.SampleDesc.Count=1;
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        return device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&result));
    }
    static D3D12_SHADER_RESOURCE_VIEW_DESC arraySrv(const ReflectionProbeNativeCube& first,UINT cubes)
    {
        auto result=first.arraySrv(); result.TextureCubeArray.NumCubes=cubes; return result;
    }
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
    static void copyCube(ID3D12GraphicsCommandList* list,const ReflectionProbeNativeCube& cube,
        ID3D12Resource* array,UINT compactIndex)
    {
        const UINT levels=cube.info().mipLevels;
        auto* source=cube.resource();
        transition(list,source,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        for(UINT face=0;face<6;++face) for(UINT mip=0;mip<levels;++mip)
        {
            D3D12_TEXTURE_COPY_LOCATION from{}; from.pResource=source;
            from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; from.SubresourceIndex=mip+face*levels;
            D3D12_TEXTURE_COPY_LOCATION to{}; to.pResource=array;
            to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            to.SubresourceIndex=mip+(compactIndex*6+face)*levels;
            // Preserve the native packed format and every existing mip. There
            // is no pixel upload, readback, conversion or synthesized cube.
            list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        }
        transition(list,source,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
public:
    NativeSpatialProbeResources()=default;
    NativeSpatialProbeResources(const NativeSpatialProbeResources&)=delete;
    NativeSpatialProbeResources& operator=(const NativeSpatialProbeResources&)=delete;

    bool ready() const
    {
        return mDevice && mQueue && mIrradiance && mVolume && !mElements.empty() &&
            (mElements.size()==1 || mLocalRadiance);
    }
    bool localRadianceEmpty() const { return ready() && mElements.size()==1; }
    ID3D12Resource* defaultRadiance() const
    { return mElements.empty()?nullptr:mElements[0].publication.radiance.resource(); }
    ID3D12Resource* localRadiance() const { return mLocalRadiance.Get(); }
    ID3D12Resource* irradiance() const { return mIrradiance.Get(); }
    ID3D12Resource* volume() const { return mVolume.Get(); }
    const D3D12_SHADER_RESOURCE_VIEW_DESC& defaultRadianceSrv() const { return mDefaultRadianceSrv; }
    const D3D12_SHADER_RESOURCE_VIEW_DESC& localRadianceSrv() const { return mLocalRadianceSrv; }
    const D3D12_SHADER_RESOURCE_VIEW_DESC& irradianceSrv() const { return mIrradianceSrv; }
    const D3D12_SHADER_RESOURCE_VIEW_DESC& volumeSrv() const { return mVolumeSrv; }
    const std::vector<NativeSpatialProbeElement>& elements() const { return mElements; }
    const SpatialProbeVolumeSnapshot& snapshot() const { return mSnapshot; }
    bool validOrdinaryMixedFor(ID3D12Device* device,ID3D12CommandQueue* queue,Id frame) const
    {
        Com<ID3D12Device> ownerDevice;
        if(!mMixedOrdinary || !ready() || !mMixedSelection.valid() || !mSnapshot.validFor(frame) ||
            FAILED(mDevice.As(&ownerDevice)) ||
            !sameD3D12Device(device,ownerDevice.Get()) ||
            identity(queue)!=static_cast<Id>(reinterpret_cast<std::uintptr_t>(mQueue.Get())) ||
            !NativeSpatialProbeBinding::metadataMatches(volume(),mSnapshot) ||
            mElements.size()!=mSnapshot.cubeIndices().size() || !mElements[0].publication.witness)return false;
        const auto queueToken=static_cast<Id>(reinterpret_cast<std::uintptr_t>(mQueue.Get()));
        const auto& defaults=mElements[0].publication.witness->config;
        for(std::size_t index=0;index<mElements.size();++index)
        {
            const auto& element=mElements[index];
            if(!element.publication.witness || element.cubeIndex!=mSnapshot.cubeIndices()[index] ||
                !probeOrdinaryMixedPublicationProfile(defaults,element.publication.witness->config,element.cubeIndex) ||
                !validPublication(element,device,element.publication.witness->config,queueToken))return false;
        }
        return true;
    }

private:
    HRESULT createImpl(ID3D12Device* device,ID3D12CommandQueue* queue,
        const SpatialProbeVolumeSnapshot& source,const std::vector<NativeSpatialProbeElement>& elements,
        const ProbeOrdinarySelectionObservation* mixedSelection)
    {
        if(ready()) return E_UNEXPECTED;
        if(!device || !queue || queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT || !source.ready() ||
            source.volumeBytes().size()!=SpatialProbeVolumeSnapshot::byteSize || elements.empty() ||
            elements.size()!=source.cubeIndices().size() || elements.size()>UINT16_MAX/6 ||
            source.cubeIndices()[0]!=0) return E_INVALIDARG;
        Com<IUnknown> deviceIdentity,queueIdentity;
        Com<ID3D12Device> queueDevice;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&deviceIdentity)); if(FAILED(hr)) return hr;
        hr=queue->QueryInterface(IID_PPV_ARGS(&queueIdentity)); if(FAILED(hr)) return hr;
        hr=queue->GetDevice(IID_PPV_ARGS(&queueDevice)); if(FAILED(hr)) return hr;
        if(!sameD3D12Device(device,queueDevice.Get())) return E_INVALIDARG;
        const Id queueToken=static_cast<Id>(reinterpret_cast<std::uintptr_t>(queueIdentity.Get()));
        if(!elements[0].publication.witness) return E_INVALIDARG;
        const auto config=elements[0].publication.witness->config;
        if(!config.valid() || config.probeLevel!=source.probeLevel() ||
            (mixedSelection && (!mixedSelection->valid() || !probeOrdinaryMixedDefaultProfile(config)))) return E_INVALIDARG;
        const auto backend=elements[0].expectedIdentity.backend,provider=elements[0].expectedIdentity.provider;
        std::vector<Id> resources; resources.reserve(elements.size()*2);
        DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
        for(std::size_t index=0;index<elements.size();++index)
        {
            const auto& element=elements[index];
            if(!element.publication.witness)return E_INVALIDARG;
            const auto& elementConfig=element.publication.witness->config;
            if(element.cubeIndex!=source.cubeIndices()[index] ||
                element.expectedIdentity.backend!=backend || element.expectedIdentity.provider!=provider ||
                (mixedSelection && !probeOrdinaryMixedPublicationProfile(config,elementConfig,element.cubeIndex)) ||
                !validPublication(element,device,mixedSelection?elementConfig:config,queueToken)) return E_INVALIDARG;
            if(mixedSelection)
            {
                const ProbeSourceIdentity* selected=nullptr;
                for(const auto& row:mixedSelection->rows)if(row.cubeIndex==static_cast<std::int32_t>(element.cubeIndex))selected=&row;
                if(!selected || selected->sourceSerial!=element.expectedIdentity.defaultProbe)return E_INVALIDARG;
            }
            for(std::size_t prior=0;prior<index;++prior)
                if(elements[prior].cubeIndex==element.cubeIndex ||
                    elements[prior].expectedIdentity.defaultProbe==element.expectedIdentity.defaultProbe)
                    return E_INVALIDARG;
            const auto currentFormat=element.publication.radiance.srv().Format;
            if(index && currentFormat!=format) return E_INVALIDARG;
            format=currentFormat;
            const Id radiance=identity(element.publication.radiance.resource());
            const Id irradiance=identity(element.publication.irradiance.resource());
            if(!radiance || !irradiance || radiance==irradiance) return E_INVALIDARG;
            for(Id prior:resources) if(prior==radiance || prior==irradiance) return E_INVALIDARG;
            resources.push_back(radiance); resources.push_back(irradiance);
        }
        // All validation and allocation precedes the commit. A failed create
        // leaves no partly admitted bank and records no GPU work.
        auto retained=elements;
        if(mixedSelection)for(auto& element:retained)
            element.publication.witness=std::make_shared<const ReflectionProbePublishedGeneration>(*element.publication.witness);
        auto retainedSnapshot=source;
        ProbeOrdinarySelectionObservation retainedSelection;
        if(mixedSelection)retainedSelection=*mixedSelection;
        Com<ID3D12Resource> localRadiance,irradiance,volume;
        const UINT count=static_cast<UINT>(elements.size());
        if(count>1)
        {
            hr=arrayTexture(device,retained[0].publication.radiance,count-1,localRadiance);
            if(FAILED(hr)) return hr;
        }
        hr=arrayTexture(device,retained[0].publication.irradiance,count,irradiance);
        if(FAILED(hr)) return hr;
        D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width=source.volumeBytes().size(); buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;
        buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES upload{}; upload.Type=D3D12_HEAP_TYPE_UPLOAD;
        hr=device->CreateCommittedResource(&upload,D3D12_HEAP_FLAG_NONE,&buffer,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&volume));
        if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE noRead{0,0};
        hr=volume->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        // The only CPU upload is the shader's raw influence metadata ABI.
        std::memcpy(mapped,source.volumeBytes().data(),source.volumeBytes().size());
        const D3D12_RANGE written{0,source.volumeBytes().size()}; volume->Unmap(0,&written);
        auto localSrv=arraySrv(retained[0].publication.radiance,count>1?count-1:1);
        auto irradianceSrv=arraySrv(retained[0].publication.irradiance,count);
        D3D12_SHADER_RESOURCE_VIEW_DESC volumeSrv{}; volumeSrv.Format=DXGI_FORMAT_R32_TYPELESS;
        volumeSrv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        volumeSrv.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
        volumeSrv.Buffer.NumElements=static_cast<UINT>(source.volumeBytes().size()/sizeof(std::uint32_t));
        volumeSrv.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW;
        mDefaultRadianceSrv=retained[0].publication.radiance.srv();
        // With no locals, this description creates an unused typed null SRV.
        mLocalRadianceSrv=localSrv; mIrradianceSrv=irradianceSrv; mVolumeSrv=volumeSrv;
        mElements=std::move(retained); mDevice=std::move(deviceIdentity); mQueue=std::move(queueIdentity);
        mSnapshot=std::move(retainedSnapshot);
        mMixedOrdinary=mixedSelection!=nullptr; mMixedSelection=std::move(retainedSelection);
        mLocalRadiance=std::move(localRadiance); mIrradiance=std::move(irradiance); mVolume=std::move(volume);
        return S_OK;
    }

public:
    // Original admission remains a same-configuration bank, including domain.
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,
        const SpatialProbeVolumeSnapshot& source,const std::vector<NativeSpatialProbeElement>& elements)
    {return createImpl(device,queue,source,elements,nullptr);}

    // Explicit ordinary scene profile. Each original completed witness keeps
    // its own domain; this admits no source-only clear pair or phase scaling.
    HRESULT createOrdinaryMixed(ID3D12Device* device,ID3D12CommandQueue* queue,
        const ProbeOrdinarySelectionObservation& selection,const std::vector<NativeSpatialProbeElement>& elements)
    {return createImpl(device,queue,selection.spatial,elements,&selection);}

    bool record(ID3D12GraphicsCommandList* list,ID3D12CommandQueue* queue)
    {
        if(!ready() || mRecorded || !list || !queue ||
            list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            identity(queue)!=static_cast<Id>(reinterpret_cast<std::uintptr_t>(mQueue.Get()))) return false;
        Com<ID3D12Device> listDevice,queueDevice,ownerDevice;
        Com<IUnknown> listIdentity;
        if(FAILED(list->GetDevice(IID_PPV_ARGS(&listDevice))) ||
            FAILED(queue->GetDevice(IID_PPV_ARGS(&queueDevice))) ||
            FAILED(list->QueryInterface(IID_PPV_ARGS(&listIdentity))) ||
            FAILED(mDevice.As(&ownerDevice)) ||
            !sameD3D12Device(listDevice.Get(),ownerDevice.Get()) ||
            !sameD3D12Device(queueDevice.Get(),ownerDevice.Get())) return false;
        // Validate the actual recording list and supplied queue before the
        // one-use guard or any command-list mutation. No replay is permitted.
        mRecorded=true;
        mRecordedList=std::move(listIdentity);
        for(UINT index=0;index<static_cast<UINT>(mElements.size());++index)
        {
            if(index) copyCube(list,mElements[index].publication.radiance,mLocalRadiance.Get(),index-1);
            copyCube(list,mElements[index].publication.irradiance,mIrradiance.Get(),index);
        }
        if(mLocalRadiance) transition(list,mLocalRadiance.Get(),D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(list,mIrradiance.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        return true;
    }

    // Stack/unique ownership can still record a bank for existing callers,
    // but cannot produce a retained consumer binding. The bank's exact source
    // packet and recorded list are authoritative, never caller-supplied copies.
    std::shared_ptr<const NativeSpatialProbeBinding> binding(float radianceScale,float irradianceScale) const
    {
        if(!ready() || !mRecorded || !mRecordedList || !mSnapshot.ready()) return {};
        const auto owner=weak_from_this().lock();
        if(!owner) return {};
        ReflectionProbeGpuSourceInputs defaults;
        defaults.radiance=mElements[0].publication.radiance;
        defaults.irradiance=mElements[0].publication.irradiance;
        defaults.radianceScale=radianceScale; defaults.irradianceScale=irradianceScale;
        auto result=std::shared_ptr<NativeSpatialProbeBinding>(new NativeSpatialProbeBinding());
        if(!result->install(mSnapshot,defaults,
            static_cast<float>(defaults.radiance.info().mipLevels-1),owner,
            defaultRadiance(),localRadiance(),irradiance(),volume(),
            mDefaultRadianceSrv,mLocalRadianceSrv,mIrradianceSrv,mVolumeSrv,mRecordedList.Get(),
            NativeSpatialProbeBindingRole::Ordinary)) return {};
        return result;
    }
};
}
