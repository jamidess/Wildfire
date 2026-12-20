// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Genuine same-level default scene with native spatial source feedback.
#pragma once
#include "firedodo_native_probe_default_capture.h"
#include "firedodo_native_probe_publication_registry.h"
#include "firedodo_native_probe_default_post_scene.h"
#include "firedodo_native_reflection_probe_source_scene.h"
#include "firedodo_native_reflection_probe_water_checkpoint.h"
#include "firedodo_native_water_scene_recorder.h"

namespace firedodo_native
{
struct ProbeDefaultSourcePacket
{
    ProbeDefaultCapturedFace capture;
    NativeProbeSourceResolution resolution;
};

// Reconstruct the resolver from immutable leases instead of trusting a public
// Ready flag. Bootstrap remains source-only and is never a scene witness.
inline bool validateProbeDefaultSourceResolution(const ProbeDefaultCapturedFace& capture,
    const NativeProbeSourceResolution& resolution,std::string* diagnostic=nullptr)
{
    const auto reject=[&](const char* why){if(diagnostic)*diagnostic=why;return false;};
    if(!validateProbeDefaultCapturedFace(capture,diagnostic) || !resolution.ready() ||
        resolution.source!=capture.source.identity || !(resolution.config==capture.config) ||
        !(resolution.producerIdentity==capture.scene.identity) || resolution.generation!=capture.scene.generation ||
        resolution.volume.frame()!=capture.spatial.frame() || resolution.volume.revision()!=capture.spatial.revision() ||
        resolution.volume.probeLevel()!=capture.spatial.probeLevel() ||
        resolution.volume.cubeIndices()!=capture.spatial.cubeIndices() ||
        resolution.volume.environmentTransform()!=capture.spatial.environmentTransform() ||
        resolution.volume.volumeBytes()!=capture.spatial.volumeBytes() ||
        !probeDefaultSameVolume(resolution.volume.volume(),capture.spatial.volume()))
        return reject("default-transport-scope");
    NativeProbePublicationRegistry validation;
    if(validation.reset(resolution.device.Get(),resolution.queue.Get(),resolution.producerIdentity.backend,
        resolution.producerIdentity.provider,resolution.source.managerEpoch,diagnostic)!=NativeProbeRegistryCheck::Ready)return false;
    const bool selectedSelf=std::find(resolution.sources.begin(),resolution.sources.end(),resolution.source)!=resolution.sources.end();
    const auto& retainedPrior=resolution.updatingPublication;
    const bool priorEmpty=!retainedPrior.witness && retainedPrior.radiance.empty() && retainedPrior.irradiance.empty();
    if(selectedSelf && !priorEmpty)return reject("default-transport-unexpected-unsampled-prior");
    if(!selectedSelf && !priorEmpty)
    {
        if(!retainedPrior.witness)return reject("default-transport-partial-unsampled-prior");
        if(validation.publish(resolution.source,resolution.producerIdentity,resolution.config,
            retainedPrior,diagnostic)!=NativeProbeRegistryCheck::Ready)return false;
    }
    for(std::size_t at=0;at<resolution.elements.size();++at)
    {
        const auto& source=resolution.sources[at];const auto& element=resolution.elements[at];
        if(source.cubeIndex<0 || static_cast<std::uint32_t>(source.cubeIndex)!=element.cubeIndex ||
            element.cubeIndex!=capture.spatial.cubeIndices()[at])return reject("default-transport-order");
        if(!element.sourceBootstrap.empty())
        {
            if(source==resolution.source || !(element.expectedIdentity==ReflectionProbeUpdateIdentity{}) ||
                element.publication.witness || !element.publication.radiance.empty() || !element.publication.irradiance.empty() ||
                validation.installBootstrap(source,capture.config,element.sourceBootstrap,diagnostic)!=NativeProbeRegistryCheck::Ready)
                return reject("default-transport-bootstrap");
        }
        else if(element.expectedIdentity.defaultProbe!=source.sourceSerial)return reject("default-transport-producer");
        else if(element.publication.witness)
        {
            if(validation.publish(source,element.expectedIdentity,element.publication.witness->config,
                element.publication,diagnostic)!=NativeProbeRegistryCheck::Ready)return false;
        }
        else if(source!=resolution.source || !element.publication.radiance.empty() || !element.publication.irradiance.empty() ||
            !(element.expectedIdentity==resolution.producerIdentity))return reject("default-transport-partial-publication");
    }
    NativeProbeSourceResolution checked;
    if(validation.resolveDefault(capture,resolution.source,resolution.producerIdentity,resolution.generation,
        resolution.updating,checked,diagnostic)!=NativeProbeRegistryCheck::Ready)return false;
    if(checked.sources!=resolution.sources)return reject("default-transport-selection");
    if(diagnostic)*diagnostic="ready";return true;
}
inline NativeProbeSourceResolution freezeProbeDefaultSourceResolution(const NativeProbeSourceResolution& resolution)
{
    auto frozen=resolution;
    if(frozen.updatingPublication.witness)
        frozen.updatingPublication.witness=std::make_shared<const ReflectionProbePublishedGeneration>(*frozen.updatingPublication.witness);
    for(auto& element:frozen.elements)if(element.publication.witness)
        element.publication.witness=std::make_shared<const ReflectionProbePublishedGeneration>(*element.publication.witness);
    return frozen;
}
inline bool makeProbeDefaultSourcePacket(const ProbeDefaultCapturedFace& capture,
    const NativeProbeSourceResolution& resolution,std::shared_ptr<const ProbeDefaultSourcePacket>& output,
    std::string* diagnostic=nullptr)
{
    output.reset();
    try
    {
        if(!validateProbeDefaultSourceResolution(capture,resolution,diagnostic))return false;
        auto packet=std::make_shared<ProbeDefaultSourcePacket>();packet->capture=capture;
        packet->resolution=freezeProbeDefaultSourceResolution(resolution);
        output=std::move(packet);return true;
    }
    catch(...){if(diagnostic)*diagnostic="default-transport-allocation";return false;}
}

inline bool makeProbeDefaultSourcePacket(const std::shared_ptr<const ProbeDefaultCapturedFace>& capture,
    const NativeProbeSourceResolution& resolution,std::shared_ptr<const ProbeDefaultSourcePacket>& output,
    std::string* diagnostic=nullptr)
{
    if(!capture){output.reset();if(diagnostic)*diagnostic="default-transport-missing-capture";return false;}
    return makeProbeDefaultSourcePacket(*capture,resolution,output,diagnostic);
}

class DefaultProbeSpatialSourceWater
{
    ReflectionProbeWaterCheckpoint mCheckpoint;
    std::shared_ptr<WaterExclusionRenderer> mExclusion;
    std::shared_ptr<const NativeSpatialProbeBinding> mBinding;
    std::vector<std::unique_ptr<NativeWaterSceneRecorder>> mWater;
    std::vector<std::unique_ptr<WaterSceneComposer>> mComposers;
    bool mAttempted=false,mRecorded=false;
public:
    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const ReflectionProbeSourceScene& source,std::shared_ptr<const NativeSpatialProbeBinding> binding,
        std::shared_ptr<WaterExclusionRenderer> exclusion,ID3D12Resource* color,ID3D12Resource* depth)
    {
        if(mAttempted || !device || !list || !binding || !binding->validFor(device,list,source.observation.frame) ||
            !exclusion || !exclusion->ready() || !exclusion->matchesDevice(device) ||
            exclusion->frame()!=source.observation.frame || !color || !depth ||
            binding->aliases(color) || binding->aliases(depth))return E_INVALIDARG;
        mAttempted=true;mBinding=std::move(binding);mExclusion=std::move(exclusion);
        if(source.water.empty()){mRecorded=true;return S_OK;}
        if(!reflectionProbeSourceSameExtent(source.waterCheckpointExtent,source.exclusionExtent) ||
            !source.waterCopySampling.captured || source.waterCopySampling.depthUnused || !source.waterSampling.captured)
            return E_INVALIDARG;
        HRESULT hr=mCheckpoint.create(device,source.observation.extent,source.waterCheckpointExtent,source.waterCopySampling);
        if(FAILED(hr))return hr;
        // Prepare every optical batch before recording the shared checkpoint.
        for(const auto& batch:source.water)
        {
            NativeWaterSceneInputs inputs;const auto& identity=batch.snapshot.identity();
            hr=inputs.captureProbeCheckpoint(device,identity.frame,identity.revision,source.observation.extent,
                source.waterCheckpointExtent,mExclusion->texture(),source.waterSampling);if(FAILED(hr))return hr;
            auto water=std::make_unique<NativeWaterSceneRecorder>();
            TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
            if(batch.snapshot.parameters().underwater)hr=water->create(device,config,batch.snapshot,batch.view,inputs);
            else hr=water->create(device,config,batch.snapshot,batch.view,inputs,nullptr,&batch.lighting,
                nullptr,nullptr,nullptr,true,nullptr,nullptr,false,nullptr,nullptr,false,nullptr,nullptr,&batch.camera,
                nullptr,mBinding,list);
            if(FAILED(hr))return hr;
            auto composer=std::make_unique<WaterSceneComposer>();hr=composer->create(device);if(FAILED(hr))return hr;
            mWater.push_back(std::move(water));mComposers.push_back(std::move(composer));
        }
        // Exclusion is produced once by the same post stage; an unconsumed
        // caller can also enter here directly, without creating a second mask.
        if(!mExclusion->recorded()){hr=mExclusion->record(list);if(FAILED(hr))return hr;}
        hr=mCheckpoint.record(list,color,depth);if(FAILED(hr))return hr;
        for(std::size_t at=0;at<mWater.size();++at)
        {
            auto& water=*mWater[at];const auto& batch=source.water[at];
            hr=water.record(list,mCheckpoint.color(),mCheckpoint.depth(),batch.view.width,batch.view.height);if(FAILED(hr))return hr;
            hr=mComposers[at]->record(list,water.outputColor(),color,batch.view.width,batch.view.height,
                false,water.outputDepth(),depth,water.outputCoverage());if(FAILED(hr))return hr;
        }
        mRecorded=true;return S_OK;
    }
    bool recorded() const{return mRecorded;}
    unsigned sceneUploadCount() const{unsigned count=0;for(const auto& water:mWater)count+=water->sceneUploadCount();return count;}
};
class DefaultProbeSpatialSourceDraw final : public ReflectionProbeNativeSourceDraw
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    using Dome=reflection_probe_source_detail::Dome;
    using Body=reflection_probe_source_detail::Body;
    using Terrain=reflection_probe_source_detail::Terrain;
    Com<ID3D12Device> mDevice;Com<IUnknown> mDeviceIdentity;
    std::shared_ptr<const ReflectionProbeSourceScene> mSource;
    std::shared_ptr<const ProbeDefaultSourcePacket> mPacket;
    Com<ID3D12CommandQueue> mQueue;
    std::shared_ptr<NativeSourceSpatialProbeResources> mFeedback;
    std::shared_ptr<const NativeSpatialProbeBinding> mBinding;
    std::shared_ptr<WaterExclusionRenderer> mExclusion;
    ProbeDefaultPostRecording mPost;
    DefaultProbeSpatialSourceWater mWater;
    ReflectionProbeUpdateConfig mConfig;
    ReflectionProbeGpuSourceInputs mEnvironment;
    reflection_probe_source_detail::SkyTargets mSky;
    reflection_probe_source_detail::Copies mCopies;
    std::vector<std::unique_ptr<Dome>> mDomes;
    std::vector<std::unique_ptr<Body>> mBodies;
    std::vector<std::unique_ptr<Terrain>> mTerrain;
    CloudOutputSnapshot mSkySnapshot;CloudEmissiveComposer mSkyComposer;
    SceneColorPreprocessor mSkyDecoder;
    Com<ID3D12Resource> mColor,mDepth;Com<ID3D12DescriptorHeap> mRtv,mDsv;
    std::string mDiagnostics;
    bool mCreated=false,mAttempted=false,mRecorded=false;

    static bool sameObservation(const ReflectionProbeFaceObservation& a,const ReflectionProbeFaceObservation& b)
    {
        return a.frame==b.frame&&a.camera==b.camera&&a.phase==b.phase&&a.face==b.face&&
            reflectionProbeSourceSameExtent(a.extent,b.extent)&&a.origin==b.origin&&
            a.view==b.view&&a.projection==b.projection&&a.nearClip==b.nearClip&&
            a.farClip==b.farClip&&a.profile==b.profile;
    }
    static bool originalMultiplyMatches(float actual,float expected)
    {
        if(!std::isfinite(actual)||!std::isfinite(expected))return false;
        if(actual==expected)return true;
        if(expected==0)return false;
        // Only the adjacent float produced by an original scalar multiply;
        // this is not an absolute epsilon that could admit a nonzero dead input.
        return actual==std::nextafter(expected,-std::numeric_limits<float>::infinity())||
            actual==std::nextafter(expected,std::numeric_limits<float>::infinity());
    }
    bool sameDevice(ID3D12Device* device) const
    { Com<IUnknown> identity;return device&&SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity)))&&identity.Get()==mDeviceIdentity.Get(); }
    HRESULT sceneTargets()
    {
        D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=1;
        HRESULT hr=mDevice->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&mRtv));if(FAILED(hr))return hr;
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        hr=mDevice->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&mDsv));if(FAILED(hr))return hr;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=mSource->observation.extent.width;desc.Height=mSource->observation.extent.height;
        desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_CLEAR_VALUE colorClear{};colorClear.Format=desc.Format;colorClear.Color[3]=1;
        hr=mDevice->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,
            &colorClear,IID_PPV_ARGS(&mColor));if(FAILED(hr))return hr;
        mDevice->CreateRenderTargetView(mColor.Get(),nullptr,mRtv->GetCPUDescriptorHandleForHeapStart());
        desc.Format=DXGI_FORMAT_R32_TYPELESS;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE clear{};clear.Format=DXGI_FORMAT_D32_FLOAT;clear.DepthStencil.Depth=1;
        hr=mDevice->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_DEPTH_WRITE,
            &clear,IID_PPV_ARGS(&mDepth));if(FAILED(hr))return hr;
        D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};dsv.Format=DXGI_FORMAT_D32_FLOAT;dsv.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        mDevice->CreateDepthStencilView(mDepth.Get(),&dsv,mDsv->GetCPUDescriptorHandleForHeapStart());return S_OK;
    }
    HRESULT createInternal(ID3D12Device* device,ID3D12CommandQueue* queue,
        std::shared_ptr<const ProbeDefaultSourcePacket> packet)
    {
        const auto fail=[&](HRESULT hr,const char* stage){mDiagnostics=std::string(stage)+
            (mDiagnostics.empty()?std::string{}:": "+mDiagnostics);return hr;};
        if(!device || !queue || !packet || !validateProbeDefaultSourceResolution(packet->capture,packet->resolution,&mDiagnostics))
            return fail(E_INVALIDARG,"native-default-spatial-packet");
        Com<IUnknown> suppliedDevice,retainedDevice;
        if(FAILED(device->QueryInterface(IID_PPV_ARGS(&suppliedDevice))) ||
            FAILED(packet->resolution.device->QueryInterface(IID_PPV_ARGS(&retainedDevice))) ||
            suppliedDevice.Get()!=retainedDevice.Get())return fail(E_INVALIDARG,"native-default-spatial-device");
        Com<IUnknown> supplied,retained;
        if(FAILED(queue->QueryInterface(IID_PPV_ARGS(&supplied))) ||
            FAILED(packet->resolution.queue->QueryInterface(IID_PPV_ARGS(&retained))) || supplied.Get()!=retained.Get())
            return fail(E_INVALIDARG,"native-default-spatial-queue");
        auto frozen=std::make_shared<ProbeDefaultSourcePacket>(*packet);
        frozen->resolution=freezeProbeDefaultSourceResolution(packet->resolution);
        mPacket=std::move(frozen);
        mSource=std::shared_ptr<const ReflectionProbeSourceScene>(mPacket,&mPacket->capture.scene);
        mConfig=mPacket->capture.config;mDevice=device;mQueue=queue;
        const auto extent=mSource->observation.extent;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&mDeviceIdentity));if(FAILED(hr))return fail(hr,"native-probe-source-device-identity");
        hr=sceneTargets();if(FAILED(hr))return fail(hr,"native-probe-source-scene-targets");
        hr=mSky.create(device,extent);if(FAILED(hr))return fail(hr,"native-probe-source-sky-targets");
        hr=mCopies.create(device);if(FAILED(hr))return fail(hr,"native-probe-source-row-copy");
        hr=mSkyComposer.create(device);if(FAILED(hr))return fail(hr,"native-probe-source-sky-composer");
        hr=mSkyDecoder.create(device,extent,SceneColorPreparation::LegacySkyGBuffer,mSource->skyPolicy.scale());
        if(FAILED(hr))return fail(hr,"native-probe-source-sky-decoder");
        for(const auto& draw:mSource->skyDomes){auto item=std::make_unique<Dome>();
            hr=item->create(device,draw,&mDiagnostics);if(FAILED(hr))return fail(hr,"native-probe-source-dome");mDomes.push_back(std::move(item));}
        for(const auto& draw:mSource->skyBodies){auto item=std::make_unique<Body>();
            hr=item->create(device,draw,mSource->observation.frame,&mDiagnostics);if(FAILED(hr))return fail(hr,"native-probe-source-body");mBodies.push_back(std::move(item));}
        for(const auto& batch:mSource->terrain){auto item=std::make_unique<Terrain>();
            hr=item->create(device,batch,&mDiagnostics);if(FAILED(hr))return fail(hr,"native-probe-source-terrain");
            if(item->legacyReceivers&&!mSource->pbrLighting.hasLegacyLightFunc()){
                mDiagnostics="native-probe-source-legacy-light-function-missing";return E_INVALIDARG;}
            mTerrain.push_back(std::move(item));}
        mExclusion=std::make_shared<WaterExclusionRenderer>();
        hr=mExclusion->create(device,mSource->exclusion);if(FAILED(hr))return fail(hr,"native-default-spatial-exclusion");
        hr=mPost.create(device,mPacket->capture.post,extent,mExclusion);
        if(FAILED(hr)){mDiagnostics=mPost.diagnostics();return fail(hr,"native-default-spatial-post");}
        return S_OK;
    }
public:
    DefaultProbeSpatialSourceDraw()=default;
    DefaultProbeSpatialSourceDraw(const DefaultProbeSpatialSourceDraw&)=delete;
    DefaultProbeSpatialSourceDraw& operator=(const DefaultProbeSpatialSourceDraw&)=delete;
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,
        std::shared_ptr<const ProbeDefaultSourcePacket> packet,std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();if(mCreated||mAttempted||mDevice)return E_UNEXPECTED;
        HRESULT hr=E_FAIL;
        try{hr=createInternal(device,queue,std::move(packet));}
        catch(const std::bad_alloc&){hr=E_OUTOFMEMORY;}
        if(diagnostics)*diagnostics=mDiagnostics;mCreated=SUCCEEDED(hr);return hr;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* hdrTarget,
        D3D12_CPU_DESCRIPTOR_HANDLE rtv,const ReflectionProbeFaceObservation& observation,
        const ReflectionProbeGpuSourceInputs& environment) override
    {
        if(!mCreated||mAttempted||!list||list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||!hdrTarget||!rtv.ptr)
            return E_INVALIDARG;
        if(!sameObservation(observation,mSource->observation)||!environment.matchesDevice(mDevice.Get())||
            !environment.matchesIdentity(mSource->identity)||!environment.matches(mPacket->resolution.updating.metadata())||
            environment.aliases(hdrTarget))return E_INVALIDARG;
        Com<ID3D12Device> listDevice,targetDevice;
        if(FAILED(list->GetDevice(IID_PPV_ARGS(&listDevice)))||!sameDevice(listDevice.Get())||
            FAILED(hdrTarget->GetDevice(IID_PPV_ARGS(&targetDevice)))||!sameDevice(targetDevice.Get()))return E_INVALIDARG;
        const auto target=hdrTarget->GetDesc();const auto extent=observation.extent;
        if(target.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||target.Width!=extent.width||target.Height!=extent.height||
            target.DepthOrArraySize!=1||target.MipLevels!=1||target.SampleDesc.Count!=1||target.SampleDesc.Quality||
            target.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT||!(target.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)||
            (target.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE))return E_INVALIDARG;
        const auto& radiance=environment.radiance.info();
        if(radiance.generation>=mSource->generation)return E_INVALIDARG;
        if(observation.phase==ReflectionProbeSourcePhase::Bounce){if(!environment.irradiance.valid()||
            environment.irradiance.info().generation!=mSource->generation)return E_INVALIDARG;}
        else if(!environment.irradiance.empty()&&environment.irradiance.info().generation!=radiance.generation)return E_INVALIDARG;
        if(!originalMultiplyMatches(mSource->pbrLighting.radianceScale,environment.radianceScale)||
            !originalMultiplyMatches(mSource->pbrLighting.irradianceScale,
                environment.irradianceScale*mSource->baseDefaultAmbiance))return E_INVALIDARG;
        mEnvironment=environment;mEnvironment.radianceScale=mSource->pbrLighting.radianceScale;
        mEnvironment.irradianceScale=mSource->pbrLighting.irradianceScale;
        if(!mEnvironment.matchesDevice(mDevice.Get()))return E_INVALIDARG;
        if(!mSource->terrain.empty()){const auto metadata=mEnvironment.metadata();
            if(!mSource->pbrLighting.validFor(observation.frame,&metadata,true))return E_INVALIDARG;}
        for(const auto& element:mPacket->resolution.elements)
            if(element.publication.radiance.aliases(hdrTarget) || element.publication.irradiance.aliases(hdrTarget) ||
                (!element.sourceBootstrap.empty() && (element.sourceBootstrap.radiance().aliases(hdrTarget) ||
                    element.sourceBootstrap.irradiance().aliases(hdrTarget))))return E_INVALIDARG;
        mFeedback=std::make_shared<NativeSourceSpatialProbeResources>();
        HRESULT feedback=mFeedback->create(mDevice.Get(),mQueue.Get(),mPacket->capture.spatial,mPacket->resolution.elements,
            0,mSource->generation,observation.phase,environment,mConfig,mPacket->capture.source.identity.managerEpoch);
        if(FAILED(feedback))return feedback;
        mAttempted=true;
        if(!mFeedback->record(list,mQueue.Get()))return E_FAIL;
        mBinding=mFeedback->binding();if(!mBinding || !mBinding->validFor(mDevice.Get(),list,observation.frame))return E_INVALIDARG;
        using reflection_probe_source_detail::transition;
        mSky.begin(list,extent);
        for(const auto& draw:mDomes)if(!draw->cloud){const auto hr=draw->record(list);if(FAILED(hr))return hr;}
        for(const auto& draw:mBodies){const auto hr=draw->record(list);if(FAILED(hr))return hr;}
        for(const auto& draw:mDomes)if(draw->cloud){const auto hr=draw->record(list);if(FAILED(hr))return hr;}
        ID3D12Resource* skyPlanes[4]{};for(unsigned n=0;n<4;++n){skyPlanes[n]=mSky.resources[n].Get();
            transition(list,skyPlanes[n],D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);}
        HRESULT hr=mSkySnapshot.create(mDevice.Get(),skyPlanes,4);if(FAILED(hr))return hr;
        hr=mSkySnapshot.record(list,skyPlanes,4);if(FAILED(hr))return hr;
        const float black[]{0,0,0,1};list->ClearRenderTargetView(mRtv->GetCPUDescriptorHandleForHeapStart(),black,0,nullptr);
        list->ClearDepthStencilView(mDsv->GetCPUDescriptorHandleForHeapStart(),D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
        hr=mSkyComposer.record(list,mSkySnapshot,mColor.Get(),extent.width,extent.height);if(FAILED(hr))return hr;
        // WLSky::endDeferredPass clears the stock G-buffer depth after sky.
        // Keep the scene's just-cleared depth1; disc/cloud depth is sky-local.
        transition(list,mColor.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        ID3D12Resource* prepared=nullptr;hr=mSkyDecoder.recordBefore(list,mColor.Get(),1,prepared);if(FAILED(hr))return hr;
        transition(list,prepared,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,mColor.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyResource(mColor.Get(),prepared);
        transition(list,mColor.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(list,prepared,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        hr=mSkyDecoder.recordAfter(list,1,prepared);if(FAILED(hr))return hr;
        const auto* pointLights=mPacket->capture.post.pointLights.lights.empty()?
            nullptr:&mPacket->capture.post.pointLights;
        const auto* spotLights=mPacket->capture.post.spotLights.lights.empty()?
            nullptr:&mPacket->capture.post.spotLights;
        for(std::size_t n=0;n<mTerrain.size();++n){hr=mTerrain[n]->record(mDevice.Get(),list,mSource->terrain[n],
            *mSource,mEnvironment,mColor.Get(),mDepth.Get(),&mDiagnostics,mBinding,pointLights,spotLights);if(FAILED(hr))return hr;}
        hr=mPost.recordBeforeWater(list,mColor.Get(),mDepth.Get());if(FAILED(hr))return hr;
        hr=mWater.record(mDevice.Get(),list,*mSource,mBinding,mExclusion,mColor.Get(),mDepth.Get());if(FAILED(hr))return hr;
        hr=mPost.recordAfterWater(list,mColor.Get(),mDepth.Get());if(FAILED(hr))return hr;
        mCopies.flipColor(mDevice.Get(),list,mColor.Get(),rtv,extent);mRecorded=true;return S_OK;
    }
    bool ready() const {return mCreated&&!mAttempted;}
    bool recorded() const {return mRecorded;}
    const std::shared_ptr<const NativeSpatialProbeBinding>& feedbackBinding() const{return mBinding;}
    const ProbeDefaultPostRecording& postRecording() const{return mPost;}
    const DefaultProbeSpatialSourceWater& waterRecording() const{return mWater;}
    const std::string& diagnostics() const {return mDiagnostics;}
    // Native screen convention. These views are diagnostic only and remain
    // owned by this callback; the producer target is the flipped cube image.
    ID3D12Resource* nativeSceneColor() const {return mRecorded?mColor.Get():nullptr;}
    ID3D12Resource* nativeSceneDepth() const {return mRecorded?mDepth.Get():nullptr;}
};
}
