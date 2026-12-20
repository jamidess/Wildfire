// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_cloud_commands.h"
#include "firedodo_native_scene_cpu_probe_internal.h"
#include "firedodo_native_reflection_probe_filter_scene.h"
#include "firedodo_native_reflection_probe_update.h"
#include "firedodo_native_reflection_probe_gpu_lease.h"
#include <memory>
#include <unordered_map>
#include <vector>

namespace firedodo_native
{
// The actual source renderer owns CPU assets/geometry and records native
// draws in the supplied list. The observation is the original per-face eye,
// not the main camera. The target is linear HDR before finalize/exposure.
// No CPU-rendered image is accepted by the producer API.
// record() leaves hdrTarget in RENDER_TARGET and the input cube resources in
// PIXEL_SHADER_RESOURCE. It never closes, executes or signals the list/queue.
class ReflectionProbeNativeSourceDraw
{
public:
    virtual ~ReflectionProbeNativeSourceDraw()=default;
    virtual HRESULT record(ID3D12GraphicsCommandList* list,
        ID3D12Resource* hdrTarget,D3D12_CPU_DESCRIPTOR_HANDLE rtv,
        const ReflectionProbeFaceObservation& observation,
        const ReflectionProbeGpuSourceInputs& environment)=0;
};

struct ReflectionProbeNativeGeneration
{
    std::shared_ptr<const ReflectionProbePublishedGeneration> witness;
    ReflectionProbeNativeCube radiance,irradiance;
    bool valid() const { return witness && radiance.valid() && irradiance.valid(); }
};

// Single-threaded producer, one actual direct queue and one authoritative
// fence. poll() never waits. The caller retains this owner until retired(),
// or through device teardown if a submission/signal failed. Destruction
// deliberately does not introduce a hidden CPU/GPU wait.
class ReflectionProbeGpuProducer
{
public:
    // Array draw callbacks must address only the RTV's slice, observation.face.
    enum class SourceTargetLayout { PerFace, Array };

private:
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    using CpuPhase = firedodo_d3d12_cutover::NativeSceneCpuPhase;
    using CpuScope = firedodo_d3d12_cutover::NativeSceneCpuPhaseScope;
    struct ResourceOwner
    {
        Com<ID3D12Resource> resource;
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        virtual ~ResourceOwner()=default;
        virtual void retire() {}
    };
    struct Work : ResourceOwner
    {
        std::unique_ptr<CloudCommandContext> commands;
        Com<ID3D12DescriptorHeap> targetViews;
        std::shared_ptr<ReflectionProbeNativeSourceDraw> draw;
        ReflectionProbeGpuSourceInputs inputs;
        std::shared_ptr<NativeReflectionProbeFilter> filter;
        UINT64 fence=0;
        void retire() override { targetViews.Reset(); draw.reset(); inputs={}; filter.reset(); }
    };
    struct SourceTargets
    {
        std::array<ReflectionProbeFaceInput,6> faces{};
        Com<ID3D12DescriptorHeap> views;
    };
    Com<ID3D12Device> mDevice;
    Com<ID3D12CommandQueue> mQueue;
    Com<ID3D12Fence> mFence;
    ReflectionProbeUpdatePolicy mPolicy;
    ReflectionProbeFilterConfig mFilterConfig;
    NativeReflectionProbeFilter::WorkingSet mFilterWorking;
    std::vector<std::shared_ptr<Work>> mFlight;
    std::unique_ptr<CloudCommandContext> mIdleCommands;
    std::unordered_map<Id,std::weak_ptr<ResourceOwner>> mResources;
    SourceTargets mDirect,mBounce;
    SourceTargetLayout mSourceTargetLayout=SourceTargetLayout::PerFace;
    ReflectionProbeNativeArtifact mBootstrap;
    UINT64 mBootstrapFence=0,mSubmitted=0;
    Id mResourceSerial=0;
    bool mAttempted=false,mCreated=false,mPoisoned=false;
    bool mCacheRetiredCommands=false;

    static bool sameD3D12Device(ID3D12Device* a, ID3D12Device* b)
    {
        if (!a || !b) return false;
        if (a == b) return true;
        Com<IUnknown> unkA, unkB;
        if (SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&unkA))) &&
            SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&unkB))) &&
            unkA.Get() == unkB.Get())
        {
            return true;
        }
        if (FAILED(a->GetDeviceRemovedReason()) || FAILED(b->GetDeviceRemovedReason()))
        {
            return false;
        }
        const LUID luidA = a->GetAdapterLuid();
        const LUID luidB = b->GetAdapterLuid();
        return (luidA.LowPart == luidB.LowPart) && (luidA.HighPart == luidB.HighPart);
    }
    static Id identity(IUnknown* object)
    {
        Com<IUnknown> actual;
        return object && SUCCEEDED(object->QueryInterface(IID_PPV_ARGS(&actual))) ?
            static_cast<Id>(reinterpret_cast<std::uintptr_t>(actual.Get())) : 0;
    }
    HRESULT checkCompletion(UINT64& completed)
    {
        if(!created() || mPoisoned)return E_UNEXPECTED;
        const auto* probe=firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest();
        CpuScope retireCpu(probe,CpuPhase::ProbeProducerRetire);
        CpuScope fenceCpu(probe,CpuPhase::ProbeProducerFencePoll);
        completed=mFence->GetCompletedValue();
        fenceCpu.finish();
        if(completed==UINT64_MAX){mPoisoned=true;return DXGI_ERROR_DEVICE_REMOVED;}
        for(auto it=mFlight.begin();it!=mFlight.end();)
        {
            auto& work=**it;
            if(!work.fence || work.fence>completed){++it;continue;}
            {
                CpuScope commandsCpu(probe,CpuPhase::ProbeCommandContextRetire);
                // The producer signal follows the context's signal on this queue.
                if(mCacheRetiredCommands && !mIdleCommands)
                    mIdleCommands=std::move(work.commands);
                else
                    work.commands.reset();
            }
            work.retire();
            it=mFlight.erase(it);
        }
        for(auto it=mResources.begin();it!=mResources.end();)
            if(it->second.expired())it=mResources.erase(it);else ++it;
        return S_OK;
    }
    HRESULT makeCommands(const std::shared_ptr<Work>& work)
    {
        const auto* probe=firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest();
        CpuScope setupCpu(probe,CpuPhase::ProbeCommandSetup);
        if(mIdleCommands)
        {
            CpuScope reuseCpu(probe,CpuPhase::ProbeCommandContextReuse);
            work->commands=std::move(mIdleCommands);
        }
        else
        {
            CpuScope createCpu(probe,CpuPhase::ProbeCommandContextCreate);
            work->commands=std::make_unique<CloudCommandContext>();
            const HRESULT hr=work->commands->create(mDevice.Get(),mQueue.Get());
            if(FAILED(hr))return hr;
        }
        return work->commands->begin();
    }
    HRESULT submit(const std::shared_ptr<Work>& work)
    {
        if(mSubmitted>=UINT64_MAX-1)return E_UNEXPECTED;
        // Retain before execution: failed Signal never proves retirement.
        mFlight.push_back(work);
        const auto* probe=firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest();
        // The command owner closes the list, executes it and signals its own fence.
        CpuScope submitCpu(probe,CpuPhase::ProbeCommandSubmit);
        HRESULT hr=work->commands->submit();
        submitCpu.finish();
        if(FAILED(hr)){mPoisoned=true;return hr;}
        work->fence=++mSubmitted;
        CpuScope signalCpu(probe,CpuPhase::ProbeProducerSignal);
        hr=mQueue->Signal(mFence.Get(),work->fence);
        signalCpu.finish();
        if(FAILED(hr)){work->fence=0;mPoisoned=true;}
        return hr;
    }
    HRESULT texture(const std::shared_ptr<ResourceOwner>& owner,UINT size,UINT slices,
        UINT levels,DXGI_FORMAT format)
    {
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=desc.Height=size;desc.DepthOrArraySize=static_cast<UINT16>(slices);
        desc.MipLevels=static_cast<UINT16>(levels);desc.Format=format;desc.SampleDesc.Count=1;
        desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear{};clear.Format=format;
        if(slices==6 && format==DXGI_FORMAT_R8G8B8A8_UNORM)clear.Color[3]=1.f;
        CpuScope allocateCpu(firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest(),CpuPhase::ProbeTargetAllocate);
        return mDevice->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&owner->resource));
    }
    ReflectionProbeNativeArtifact artifact(const std::shared_ptr<ResourceOwner>& owner,
        ReflectionProbeArtifactKind kind,Id generation,ReflectionProbeSourcePhase phase,
        UINT face,Extent extent,UINT levels)
    {
        if(!owner || !owner->resource || mResourceSerial>=invalidCompletion-1)return {};
        ReflectionProbeArtifactInfo info;
        info.identity=mPolicy.identity();info.generation=generation;info.resource=++mResourceSerial;
        info.kind=kind;info.phase=phase;info.face=face;info.extent=extent;info.mipLevels=levels;
        mResources[info.resource]=owner;
        return ReflectionProbeNativeArtifact(info,owner);
    }
    ReflectionProbeNativeCube cube(const ReflectionProbeNativeArtifact& value) const
    {
        ReflectionProbeNativeCube result;
        if(!value.valid() || !(value.info().identity==mPolicy.identity()) ||
            value.info().kind==ReflectionProbeArtifactKind::SourceHdrFace)return result;
        const auto found=mResources.find(value.info().resource);
        if(found==mResources.end())return result;
        auto owner=found->second.lock();
        if(!owner || owner.get()!=value.owner().get() || !owner->resource)return result;
        result.mArtifact=value;result.mResource=owner->resource;
        result.mSrv=owner->srv;result.mOwner=std::move(owner);return result;
    }
    static void shaderRead(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        UINT subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES)
    {
        D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,subresource,
            D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        list->ResourceBarrier(1,&barrier);
    }
    HRESULT prepareSourceTarget(const std::shared_ptr<Work>& work,const SourceTargets& targets,
        UINT size,UINT slice,D3D12_CPU_DESCRIPTOR_HANDLE& rtv)
    {
        const bool useArray=mSourceTargetLayout==SourceTargetLayout::Array;
        if(targets.views)
        {
            // Every Work keeps the resource and its immutable RTV heap through its fence.
            work->resource=targets.faces[0].resource;
            work->targetViews=targets.views;
        }
        else
        {
            const UINT count=useArray?static_cast<UINT>(targets.faces.size()):1u;
            HRESULT hr;
            {
                CpuScope allocateCpu(firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest(),
                    useArray?CpuPhase::ProbeSourceArrayAllocate:CpuPhase::ProbeSourceFaceTargetAllocate);
                hr=texture(work,size,count,1,DXGI_FORMAT_R16G16B16A16_FLOAT);
            }
            if(FAILED(hr))return hr;
            D3D12_DESCRIPTOR_HEAP_DESC descriptor{};
            descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            descriptor.NumDescriptors=count;
            hr=mDevice->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&work->targetViews));
            if(FAILED(hr))return hr;

            auto handle=work->targetViews->GetCPUDescriptorHandleForHeapStart();
            if(useArray)
            {
                D3D12_RENDER_TARGET_VIEW_DESC view{};
                view.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
                view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
                view.Texture2DArray.ArraySize=1;
                const auto stride=mDevice->GetDescriptorHandleIncrementSize(descriptor.Type);
                for(UINT face=0;face<count;++face)
                {
                    view.Texture2DArray.FirstArraySlice=face;
                    mDevice->CreateRenderTargetView(work->resource.Get(),&view,handle);
                    handle.ptr+=stride;
                }
            }
            else
            {
                mDevice->CreateRenderTargetView(work->resource.Get(),nullptr,handle);
            }
        }
        rtv=work->targetViews->GetCPUDescriptorHandleForHeapStart();
        if(slice)rtv.ptr+=SIZE_T(slice)*mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        return S_OK;
    }
    HRESULT filter(bool radiance,std::string* diagnostics)
    {
        const auto* probe=firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest();
        CpuScope filterCpu(probe,CpuPhase::ProbeFilterJob);
        const bool reuseStorage = !probe || !probe->bypassProbeFilterStorageReuse;
        using FilterOutput = NativeReflectionProbeFilter::Output;
        const auto jobOutput = radiance ? FilterOutput::Radiance : FilterOutput::Irradiance;
        // poll() calls this only after the producer fence retires all Work.
        // Bound the retained workspace to the production probe resolution.
        constexpr UINT retainedFilterResolution = 64;
        auto* workspace = reuseStorage && mFilterConfig.resolution == retainedFilterResolution
            ? &mFilterWorking : nullptr;
        auto work=std::make_shared<Work>();
        work->filter=std::make_shared<NativeReflectionProbeFilter>();
        HRESULT hr=work->filter->createForProducer(mDevice.Get(), mFilterConfig,
            radiance ? mBounce.faces : mDirect.faces, diagnostics,
            reuseStorage ? jobOutput : FilterOutput::Both, workspace);
        if(FAILED(hr))return hr;
        hr=makeCommands(work);if(FAILED(hr))return hr;
        CpuScope recordCpu(probe,CpuPhase::ProbeFilterRecord);
        auto* list=work->commands->list();
        if(!work->filter->recordSources(list) ||
            !(radiance?work->filter->recordRadiance(list):work->filter->recordIrradiance(list)))return E_FAIL;
        recordCpu.finish();
        // Publication owns a fresh texture independently of Work and the workspace.
        auto output=std::make_shared<ResourceOwner>();
        output->resource=radiance?work->filter->radiance():work->filter->irradiance();
        output->srv=radiance?work->filter->cubeSrv():work->filter->irradianceSrv();
        const UINT size=radiance?mFilterConfig.resolution:mFilterConfig.irradianceResolution;
        auto result=artifact(output,radiance?ReflectionProbeArtifactKind::Radiance:
            ReflectionProbeArtifactKind::Irradiance,mPolicy.generation(),
            radiance?ReflectionProbeSourcePhase::Bounce:ReflectionProbeSourcePhase::Direct,
            0,{size,size},radiance?mFilterConfig.mipLevels():1);
        if(!result.valid())return E_UNEXPECTED;
        hr=submit(work);if(FAILED(hr))return hr;
        const auto accepted=radiance?mPolicy.attachRadiance(result,work->fence):
            mPolicy.attachIrradiance(result,work->fence);
        if(accepted!=ReflectionProbeUpdateCheck::Ready){mPoisoned=true;return E_UNEXPECTED;}
        return S_OK;
    }
public:
    ReflectionProbeGpuProducer()=default;
    ReflectionProbeGpuProducer(const ReflectionProbeGpuProducer&)=delete;
    ReflectionProbeGpuProducer& operator=(const ReflectionProbeGpuProducer&)=delete;
    bool created() const { return mCreated && mDevice && mQueue && mFence; }
    bool poisoned() const { return mPoisoned; }
    bool retired() const { return created() && !mPoisoned && mFlight.empty(); }
    const ReflectionProbeUpdatePolicy& policy() const { return mPolicy; }
    UINT64 submitted() const { return mSubmitted; }

    // Read-only preflight for a source scheduler. These are the same owned
    // native leases and phase scales that recordFace supplies to its draw;
    // a caller must still revalidate them in that draw's actual callback.
    ReflectionProbeGpuSourceInputs sourceInputs() const
    {
        ReflectionProbeGpuSourceInputs result;
        if(!created() || mPoisoned)return result;
        const auto source=mPolicy.source();
        if(!source.ready)return result;
        result.radiance=cube(source.radiance);
        result.irradiance=cube(source.irradiance);
        result.radianceScale=source.radianceScale;
        result.irradianceScale=source.irradianceScale;
        return result;
    }

    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,
        ReflectionProbeUpdateIdentity requested,ReflectionProbeUpdateConfig config,bool hdr=true,
        SourceTargetLayout sourceLayout=SourceTargetLayout::PerFace,bool cacheRetiredCommands=false)
    {
        CpuScope bootstrapCpu(firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest(),
            CpuPhase::ProbeProducerBootstrap);
        if(mAttempted)return E_UNEXPECTED;
        if(!device || !queue || queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            !config.valid())return E_INVALIDARG;
        Com<ID3D12Device> queueDevice;
        HRESULT hr=queue->GetDevice(IID_PPV_ARGS(&queueDevice));if(FAILED(hr))return hr;
        if(!sameD3D12Device(device,queueDevice.Get()))return E_INVALIDARG;
        ReflectionProbeFilterConfig filterConfig;filterConfig.resolution=config.resolution;filterConfig.hdr=hdr;
        if(!filterConfig.valid())return E_INVALIDARG;
        mAttempted=true;
        Com<ID3D12Fence> fence;
        hr=device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence));if(FAILED(hr))return hr;
        requested.queue=identity(queue);requested.fence=identity(fence.Get());
        if(mPolicy.reset(requested,config)!=ReflectionProbeUpdateCheck::Ready)return E_INVALIDARG;
        mDevice=device;mQueue=queue;mFence=std::move(fence);mFilterConfig=filterConfig;
        mSourceTargetLayout=sourceLayout;
        mCacheRetiredCommands=cacheRetiredCommands;
        auto work=std::make_shared<Work>();
        hr=texture(work,config.resolution,6,mFilterConfig.mipLevels(),
            hdr?DXGI_FORMAT_R11G11B10_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM);if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_HEAP_DESC views{};views.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        views.NumDescriptors=6*mFilterConfig.mipLevels();
        hr=device->CreateDescriptorHeap(&views,IID_PPV_ARGS(&work->targetViews));if(FAILED(hr))return hr;
        hr=makeCommands(work);if(FAILED(hr))return hr;
        auto target=work->targetViews->GetCPUDescriptorHandleForHeapStart();
        const auto stride=device->GetDescriptorHandleIncrementSize(views.Type);
        for(UINT face=0;face<6;++face)for(UINT mip=0;mip<mFilterConfig.mipLevels();++mip)
        {
            D3D12_RENDER_TARGET_VIEW_DESC view{};view.Format=work->resource->GetDesc().Format;
            view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2DARRAY;view.Texture2DArray.MipSlice=mip;
            view.Texture2DArray.FirstArraySlice=face;view.Texture2DArray.ArraySize=1;
            device->CreateRenderTargetView(work->resource.Get(),&view,target);
            const float zero[4]={0,0,0,hdr?0.f:1.f};
            work->commands->list()->ClearRenderTargetView(target,zero,0,nullptr);
            target.ptr+=stride;
        }
        shaderRead(work->commands->list(),work->resource.Get());
        work->srv.Format=work->resource->GetDesc().Format;work->srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBE;
        work->srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        work->srv.TextureCube.MipLevels=mFilterConfig.mipLevels();
        mBootstrap=artifact(work,ReflectionProbeArtifactKind::ClearedRadiance,0,
            ReflectionProbeSourcePhase::Direct,0,{config.resolution,config.resolution},mFilterConfig.mipLevels());
        if(!mBootstrap.valid())return E_UNEXPECTED;
        hr=submit(work);if(FAILED(hr))return hr;
        mBootstrapFence=work->fence;mCreated=true;return S_OK;
    }

    HRESULT poll(std::string* diagnostics=nullptr)
    {
        UINT64 completed=0;HRESULT hr=checkCompletion(completed);if(FAILED(hr))return hr;
        if(mBootstrap.valid())
        {
            if(completed<mBootstrapFence)return E_PENDING;
            if(mPolicy.installBootstrap(mBootstrap,mBootstrapFence,completed)!=ReflectionProbeUpdateCheck::Ready)
                return E_UNEXPECTED;
            mBootstrap={};mBootstrapFence=0;
        }
        const auto advanced=mPolicy.advance(completed);
        if(advanced!=ReflectionProbeUpdateCheck::Ready && advanced!=ReflectionProbeUpdateCheck::NotReady)return E_UNEXPECTED;
        if(mPolicy.stage()==ReflectionProbeUpdateStage::AwaitIrradiance ||
            mPolicy.stage()==ReflectionProbeUpdateStage::AwaitRadiance)
        {
            // Retire the last source face before allocating a filter owner.
            // This also bounds a scheduler's source/filter work to one
            // submitted owner without waiting on the CPU.
            if(!mFlight.empty())return E_PENDING;
            return filter(mPolicy.stage()==ReflectionProbeUpdateStage::AwaitRadiance,diagnostics);
        }
        if(mPolicy.stage()==ReflectionProbeUpdateStage::AwaitPublication)
        {
            const auto* probe=firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest();
            CpuScope publishCpu(probe,CpuPhase::ProbePublishPolicy);
            const auto published=mPolicy.publish(completed);
            publishCpu.finish();
            if(published==ReflectionProbeUpdateCheck::NotReady)return E_PENDING;
            if(published!=ReflectionProbeUpdateCheck::Ready)return E_UNEXPECTED;
            CpuScope releaseCpu(probe,CpuPhase::ProbePublishSourceTargetsRelease);
            mDirect={};mBounce={};
        }
        return advanced==ReflectionProbeUpdateCheck::NotReady?E_PENDING:S_OK;
    }

    HRESULT begin(Id generation,float resetFade=1)
    {
        HRESULT hr=poll();if(FAILED(hr))return hr;
        // Canceled generations must retire before allocating their replacement.
        if(mPolicy.stage()!=ReflectionProbeUpdateStage::Idle || !mFlight.empty())return E_PENDING;
        const auto result=mPolicy.begin(generation,resetFade);
        return result==ReflectionProbeUpdateCheck::Ready?S_OK:E_INVALIDARG;
    }

    HRESULT recordFace(const ReflectionProbeFaceObservation& observation,
        std::shared_ptr<ReflectionProbeNativeSourceDraw> draw)
    {
        if(!created() || mPoisoned || !draw ||
            mPolicy.canAcceptFace(observation)!=ReflectionProbeUpdateCheck::Ready)return E_INVALIDARG;
        const auto source=mPolicy.source();if(!source.ready)return E_PENDING;
        const auto* probe=firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest();
        CpuScope resourcesCpu(probe,CpuPhase::ProbeFaceResources);
        auto work=std::make_shared<Work>();work->draw=std::move(draw);
        work->inputs.radiance=cube(source.radiance);work->inputs.irradiance=cube(source.irradiance);
        work->inputs.radianceScale=source.radianceScale;work->inputs.irradianceScale=source.irradianceScale;
        if(!work->inputs.radiance.valid() ||
            (source.irradianceScale>0 && !work->inputs.irradiance.valid()))return E_UNEXPECTED;
        auto& targets=observation.phase==ReflectionProbeSourcePhase::Direct?mDirect:mBounce;
        const bool useArray=mSourceTargetLayout==SourceTargetLayout::Array;
        const UINT slice=useArray?observation.face:0u;
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        HRESULT hr=prepareSourceTarget(work,targets,observation.extent.width,slice,rtv);
        if(FAILED(hr))return hr;
        resourcesCpu.finish();
        hr=makeCommands(work);if(FAILED(hr))return hr;
        CpuScope recordCpu(probe,CpuPhase::ProbeFaceRecord);
        constexpr float zero[4]={0,0,0,0};
        work->commands->list()->ClearRenderTargetView(rtv,zero,0,nullptr);
        try { hr=work->draw->record(work->commands->list(),work->resource.Get(),rtv,observation,work->inputs); }
        catch(...) { hr=E_FAIL; }
        if(FAILED(hr)){cancel();return hr;}
        shaderRead(work->commands->list(),work->resource.Get(),slice);
        recordCpu.finish();
        auto result=artifact(work,ReflectionProbeArtifactKind::SourceHdrFace,mPolicy.generation(),
            observation.phase,observation.face,observation.extent,1);
        if(!result.valid())return E_UNEXPECTED;
        hr=submit(work);if(FAILED(hr))return hr;
        const auto accepted=mPolicy.acceptFace(observation,result,work->fence);
        if(accepted!=ReflectionProbeUpdateCheck::Ready){mPoisoned=true;return E_UNEXPECTED;}
        targets.faces[observation.face]={work->resource,0,slice,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        if(useArray && !targets.views)targets.views=work->targetViews;
        return S_OK;
    }

    void cancel()
    {
        mPolicy.cancelPending();mDirect={};mBounce={};
        mFilterWorking = {};
        // mFlight remains authoritative even when the logical job is canceled.
    }
    ReflectionProbeNativeGeneration published() const
    {
        ReflectionProbeNativeGeneration result;result.witness=mPolicy.published();
        if(result.witness){result.radiance=cube(result.witness->radiance);result.irradiance=cube(result.witness->irradiance);}
        return result;
    }
};
}
