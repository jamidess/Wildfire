// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_probe_ordinary_resources.h"

#include "firedodo_native_water.h"
#include "firedodo_native_sky_upload.h"
#include "firedodo_native_water_scene_resources.h"
#include "firedodo_native_water_scene_inputs.h"
#include "firedodo_native_water_lighting_resources.h"
#include "firedodo_native_water_probe_resources.h"
#include "firedodo_native_cpu_sky.h"
#include "firedodo_native_water_shadow_resources.h"
#include "firedodo_native_reflection_probe_cube_input.h"
#include "firedodo_native_spatial_probe_resources.h"

#include <d3d12.h>
#include <wrl/client.h>

#include <cstring>

namespace firedodo_native
{
class WaterResourceSet
{
    friend class WaterNormalFrameDiagnostic; // private diagnostic, never a production replacement
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mVertices,mIndices;
    Com<ID3D12DescriptorHeap> mSrvHeap,mSamplerHeap;
    std::vector<SkyTextureUpload> mTextures;
    std::array<WaterFloatTextureUpload,3> mSceneTextures;
    NativeWaterSceneInputs mNativeScene;
    WaterLightingConstantBuffer mLighting;
    ReflectionProbeCubeInput mProbe;
    ReflectionProbeNativeCube mNativeIrradiance;
    std::shared_ptr<const NativeSpatialProbeBinding> mSourceSpatial;
    std::shared_ptr<NativeOrdinaryProbeResources> mOrdinaryProbes;
    WaterProbeArrayTextureUpload mLocalProbes;
    WaterProbeVolumeBuffer mProbeVolume;
    WaterIrradianceArrayTextureUpload mIrradiance;
    WaterShadowTextureSet mShadows;
    std::vector<WaterDraw> mDraws;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    WaterIdentity mIdentity{};
    std::uint32_t mSceneWidth=0,mSceneHeight=0;
    WaterSceneSampler mDepthSampler{};
    bool mUploaded=false,mHasScene=false,mHasProbe=false,mHasLocalProbes=false,mHasProbeVolume=false,
        mHasIrradiance=false,mHasShadow=false;
public:
    WaterResourceSet()=default;
    WaterResourceSet(const WaterResourceSet&)=delete;
    WaterResourceSet& operator=(const WaterResourceSet&)=delete;
    WaterResourceSet(WaterResourceSet&&)=default;
    WaterResourceSet& operator=(WaterResourceSet&&)=default;
    bool ready() const { return mIdentity.valid() && mVertices && mIndices && mSrvHeap &&
        mSamplerHeap && mLighting.ready() && !mTextures.empty() && !mDraws.empty(); }
    const std::vector<WaterDraw>& draws() const { return mDraws; }
    ID3D12DescriptorHeap* srvHeap() const { return mSrvHeap.Get(); }
    ID3D12DescriptorHeap* samplerHeap() const { return mSamplerHeap.Get(); }
    D3D12_GPU_DESCRIPTOR_HANDLE srv() const { return mSrvHeap->GetGPUDescriptorHandleForHeapStart(); }
    D3D12_GPU_DESCRIPTOR_HANDLE sampler() const { return mSamplerHeap->GetGPUDescriptorHandleForHeapStart(); }
    bool hasScene() const { return mHasScene; }
    bool hasLighting() const { return mLighting.hasLighting(); }
    bool hasProbe() const { return mHasProbe; }
    bool nativeDefaultProbes() const { return mHasProbe && mProbe.native(); }
    unsigned defaultProbeUploadCount() const
    { return unsigned(mHasProbe && !mProbe.native())+unsigned(mHasIrradiance && !mSourceSpatial && !mOrdinaryProbes && !mNativeIrradiance.valid()); }
    bool hasLocalProbes() const { return mHasLocalProbes; }
    bool hasProbeVolume() const { return mHasProbeVolume; }
    bool hasIrradiance() const { return mHasIrradiance; }
    bool hasShadow() const { return mHasShadow; }
    bool nativeDirectionalShadows() const { return mHasShadow && mShadows.nativeDirectionalShadows(); }
    unsigned shadowDepthUploadCount() const { return mHasShadow?mShadows.shadowDepthUploadCount():0u; }
    bool shadowInputAliases(ID3D12Resource* resource) const { return mHasShadow && mShadows.aliases(resource); }
    bool probeInputAliases(ID3D12Resource* resource) const
    { return (mHasProbe && mProbe.aliases(resource)) || mNativeIrradiance.aliases(resource) ||
        (resource && mHasProbeVolume && mProbeVolume.buffer()==resource) ||
        (mSourceSpatial && mSourceSpatial->aliases(resource)) || (mOrdinaryProbes && mOrdinaryProbes->aliases(resource)); }
    D3D12_GPU_VIRTUAL_ADDRESS lightingAddress() const { return mLighting.address(); }
    std::uint32_t sceneWidth() const { return mSceneWidth; }
    std::uint32_t sceneHeight() const { return mSceneHeight; }
    bool nativeSceneInputs() const { return mNativeScene.ready(); }
    unsigned sceneUploadCount() const { return mHasScene && !nativeSceneInputs()?3u:0u; }
    ID3D12Resource* sceneColorResource() const { return nativeSceneInputs()?mNativeScene.color():mHasScene?mSceneTextures[0].texture.Get():nullptr; }
    ID3D12Resource* sceneDepthResource() const { return nativeSceneInputs()?mNativeScene.depth():mHasScene?mSceneTextures[1].texture.Get():nullptr; }
    ID3D12Resource* sceneExclusionResource() const { return nativeSceneInputs()?mNativeScene.exclusion():mHasScene?mSceneTextures[2].texture.Get():nullptr; }
    const WaterSceneSampler& sceneDepthSampler() const { return mDepthSampler; }
    HRESULT preflightNativeScene(ID3D12Device* device,ID3D12Resource* color,ID3D12Resource* depth) const
    {
        if(!nativeSceneInputs() || shadowInputAliases(color) || shadowInputAliases(depth) ||
            shadowInputAliases(mNativeScene.exclusion()) || probeInputAliases(color) || probeInputAliases(depth) ||
            probeInputAliases(mNativeScene.exclusion())) return E_INVALIDARG;
        return mNativeScene.preflight(device,color,depth);
    }
    HRESULT bindNativeScene(ID3D12Device* device,ID3D12Resource* color,ID3D12Resource* depth)
    {
        if(mUploaded) return E_UNEXPECTED; // Never rewrite a submitted descriptor generation.
        HRESULT hr=preflightNativeScene(device,color,depth); if(FAILED(hr)) return hr;
        hr=mNativeScene.bind(device,color,depth); if(FAILED(hr)) return hr;
        auto descriptor=mSrvHeap->GetCPUDescriptorHandleForHeapStart();
        const UINT step=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        descriptor.ptr+=2*step;
        const DXGI_FORMAT formats[]={DXGI_FORMAT_R16G16B16A16_FLOAT,mNativeScene.depthSrvFormat(),DXGI_FORMAT_R8_UNORM};
        ID3D12Resource* resources[]={mNativeScene.color(),mNativeScene.depth(),mNativeScene.exclusion()};
        for(unsigned i=0;i<3;++i) {
            D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.Format=formats[i];
            view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
            view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; view.Texture2D.MipLevels=1;
            device->CreateShaderResourceView(resources[i],&view,descriptor); descriptor.ptr+=step;
        }
        return S_OK;
    }
    HRESULT create(ID3D12Device* device,const WaterSnapshot& source,
        const WaterSceneInputSnapshot* scene=nullptr,
        const WaterLightingSnapshot* lighting=nullptr,
        const WaterProbeSnapshot* probe=nullptr,
        const WaterProbeArraySnapshot* localProbes=nullptr,
        const WaterProbeVolumeSnapshot* probeVolume=nullptr,
        const WaterIrradianceArraySnapshot* irradiance=nullptr,
        const WaterShadowSnapshot* shadow=nullptr,const DirectionalShadowRenderer* nativeShadows=nullptr,
        const NativeWaterSceneInputs* nativeScene=nullptr,
        const ReflectionProbeGpuSourceInputs* nativeDefaults=nullptr,
        const WaterSourceCamera* sourceCamera=nullptr,
        const ReflectionProbeGpuSourceInputs* ordinaryNativeDefaults=nullptr,
        std::shared_ptr<const NativeSpatialProbeBinding> sourceSpatial={},
        ID3D12GraphicsCommandList* sourceList=nullptr,
        std::shared_ptr<NativeOrdinaryProbeResources> ordinaryProbes={})
    {
        if(!device || !source.ready()) return E_INVALIDARG;
        const bool class2=lighting && lighting->policy().class2CpuSky;
        if((nativeDefaults && ordinaryNativeDefaults) || (sourceSpatial && (nativeDefaults || ordinaryNativeDefaults))) return E_INVALIDARG;
        if(ordinaryProbes && (nativeDefaults || ordinaryNativeDefaults || sourceSpatial || sourceList || sourceCamera))return E_INVALIDARG;
        const bool spatialSource=static_cast<bool>(sourceSpatial);
        const bool anySpatial=spatialSource || ordinaryProbes;
        const bool probeSource=nativeDefaults!=nullptr || spatialSource;
        const bool ordinaryProbe=ordinaryNativeDefaults!=nullptr || ordinaryProbes;
        const auto* boundDefaults=ordinaryProbes?&ordinaryProbes->defaultInputs():spatialSource?&sourceSpatial->defaultInputs():(probeSource?nativeDefaults:ordinaryNativeDefaults);
        const bool nativeProbe=boundDefaults!=nullptr;
        if(probeSource ? (!sourceCamera || !sourceCamera->matches(source.identity().frame,source.identity().revision) ||
            source.parameters().underwater) : sourceCamera!=nullptr)return E_INVALIDARG;
        if(nativeProbe && (!boundDefaults->matchesDevice(device) || class2 || probe || irradiance ||
            !nativeScene || !lighting ||
            (anySpatial?(localProbes || probeVolume):
                (!localProbes || !localProbes->cubes().empty() || !probeVolume || probeVolume->influences().size()!=1)) ||
            boundDefaults->aliases(nativeScene->color()) || boundDefaults->aliases(nativeScene->depth()) ||
            boundDefaults->aliases(nativeScene->exclusion())))return E_INVALIDARG;
        if(probeSource && (shadow || nativeShadows || !nativeScene->probeCheckpoint()))return E_INVALIDARG;
        if(spatialSource && (!sourceSpatial->sourceFeedback() || !sourceList || !sourceSpatial->validFor(device,sourceList,source.identity().frame) ||
            sourceSpatial->snapshot().probeLevel()!=source.parameters().productionProbeLevel ||
            source.parameters().productionProbeLevel<1 || source.parameters().productionProbeLevel>3 ||
            lighting->environmentTransform()!=sourceSpatial->snapshot().environmentTransform() ||
            lighting->policy().level!=sourceSpatial->snapshot().probeLevel() ||
            lighting->policy().maxProbeLod!=sourceSpatial->maxProbeLod() ||
            sourceSpatial->aliases(nativeScene->color()) || sourceSpatial->aliases(nativeScene->depth()) ||
            sourceSpatial->aliases(nativeScene->exclusion())))return E_INVALIDARG;
        if(ordinaryProbes && (!ordinaryProbes->validFor(device,source.identity().frame) ||
            ordinaryProbes->snapshot().probeLevel()!=source.parameters().productionProbeLevel ||
            lighting->environmentTransform()!=ordinaryProbes->snapshot().environmentTransform() ||
            lighting->policy().level!=ordinaryProbes->snapshot().probeLevel() ||
            lighting->policy().maxProbeLod!=ordinaryProbes->maxProbeLod() ||
            ordinaryProbes->aliases(nativeScene->color()) || ordinaryProbes->aliases(nativeScene->depth()) ||
            ordinaryProbes->aliases(nativeScene->exclusion())))return E_INVALIDARG;
        // Ordinary consumers use a completed publication on the main scene,
        // never source feedback or its independent CopyDepth checkpoint. The
        // underside shader samples no probes and keeps its existing no-probe
        // admission; its caller leaves this optional argument null.
        if(ordinaryProbe && (source.parameters().underwater || nativeScene->probeCheckpoint() ||
            boundDefaults->radiance.info().kind!=ReflectionProbeArtifactKind::Radiance ||
            boundDefaults->radiance.info().phase!=ReflectionProbeSourcePhase::Bounce ||
            !boundDefaults->radiance.info().generation || !boundDefaults->irradiance.valid() ||
            boundDefaults->irradiance.info().phase!=ReflectionProbeSourcePhase::Direct ||
            boundDefaults->radiance.info().generation!=boundDefaults->irradiance.info().generation))return E_INVALIDARG;
        if(nativeProbe && !anySpatial) {
            const auto& influence=probeVolume->influences().front();
            if(influence.sphere[3]!=4096.f || influence.index[0]!=0 ||
                !influence.neighbors.empty() ||
                influence.parameters[0]!=boundDefaults->irradianceScale ||
                influence.parameters[1]!=boundDefaults->radianceScale)return E_INVALIDARG;
            if(nativeShadows)for(unsigned cascade=0;cascade<4;++cascade)
                if(boundDefaults->aliases(nativeShadows->resource(cascade)))return E_INVALIDARG;
        }
        if(class2 && (!probe || !validClass2CpuSky(*probe,source.identity().frame) ||
            localProbes || probeVolume || irradiance)) return E_INVALIDARG;
        if(scene && (!scene->ready() || scene->frame()!=source.identity().frame ||
           scene->revision()!=source.identity().revision)) return E_INVALIDARG;
        if(nativeScene && (scene || !nativeScene->matchesDevice(device) ||
            nativeScene->frame()!=source.identity().frame || nativeScene->revision()!=source.identity().revision)) return E_INVALIDARG;
        if(nativeScene && nativeShadows) for(unsigned i=0;i<4;++i)
            if(nativeShadows->resource(i)==nativeScene->exclusion()) return E_INVALIDARG;
        if(source.parameters().comparisonColorPrecision!=WaterColorPrecision::Unspecified &&
            ((!scene && !nativeScene) || !(nativeScene?nativeScene->sampling().captured:scene->sampling().captured))) return E_INVALIDARG;
        if(probe && (!probe->ready() || probe->frame()!=source.identity().frame ||
           probe->revision()!=source.identity().revision)) return E_INVALIDARG;
        if(localProbes && ((!probe && !nativeProbe) || !localProbes->ready() ||
           localProbes->frame()!=source.identity().frame ||
           localProbes->revision()!=source.identity().revision)) return E_INVALIDARG;
        if(probeVolume && (!localProbes || !probeVolume->ready() ||
           probeVolume->frame()!=source.identity().frame ||
           probeVolume->revision()!=source.identity().revision)) return E_INVALIDARG;
        if(irradiance && (!probeVolume || !irradiance->ready() ||
           irradiance->frame()!=source.identity().frame ||
           irradiance->revision()!=source.identity().revision)) return E_INVALIDARG;
        if(shadow && ((!irradiance && !nativeProbe && !class2) || !shadow->ready() ||
           shadow->frame()!=source.identity().frame ||
           shadow->revision()!=source.identity().revision)) return E_INVALIDARG;
        if(!waterShadowInputsValid(device,shadow,nativeShadows)) return E_INVALIDARG;
        WaterResourceSet candidate; D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        const auto makeBuffer=[&](UINT64 bytes,Com<ID3D12Resource>& output,const void* data) {
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width=bytes; desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
            desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output));
            if(FAILED(hr)) return hr; void* mapped=nullptr; D3D12_RANGE empty={0,0};
            hr=output->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
            std::memcpy(mapped,data,static_cast<std::size_t>(bytes));
            const D3D12_RANGE written={0,static_cast<SIZE_T>(bytes)}; output->Unmap(0,&written); return S_OK;
        };
        const UINT64 vertexBytes=source.vertices().size()*sizeof(WaterVertex);
        const UINT64 indexBytes=source.indices().size()*sizeof(std::uint32_t);
        HRESULT hr=makeBuffer(vertexBytes,candidate.mVertices,source.vertices().data()); if(FAILED(hr)) return hr;
        hr=makeBuffer(indexBytes,candidate.mIndices,source.indices().data()); if(FAILED(hr)) return hr;
        hr=candidate.mLighting.create(device,source,lighting,shadow,nativeShadows!=nullptr,
            nativeShadows && nativeShadows->parameters().enabled,sourceCamera,spatialSource); if(FAILED(hr)) return hr;
        if(probe)
        {
            hr=candidate.mProbe.create(device,*probe); if(FAILED(hr)) return hr;
            candidate.mHasProbe=true;
        }
        if(nativeProbe)
        {
            hr=candidate.mProbe.create(device,boundDefaults->radiance);if(FAILED(hr))return hr;
            candidate.mHasProbe=true;candidate.mNativeIrradiance=boundDefaults->irradiance;
            candidate.mHasIrradiance=candidate.mNativeIrradiance.valid();
        }
        if(anySpatial)
        {
            const auto& volume=ordinaryProbes?ordinaryProbes->snapshot():sourceSpatial->snapshot();
            hr=candidate.mProbeVolume.createSpatial(device,volume);if(FAILED(hr))return hr;
            candidate.mSourceSpatial=sourceSpatial;candidate.mOrdinaryProbes=ordinaryProbes;
            candidate.mHasLocalProbes=volume.cubeIndices().size()>1;
            candidate.mHasProbeVolume=true;candidate.mHasIrradiance=true;
        }
        if(localProbes)
        {
            hr=candidate.mLocalProbes.create(device,*localProbes); if(FAILED(hr)) return hr;
            candidate.mHasLocalProbes=true;
        }
        if(probeVolume)
        {
            hr=candidate.mProbeVolume.create(device,*probeVolume,*localProbes);
            if(FAILED(hr)) return hr;
            candidate.mHasProbeVolume=true;
        }
        if(irradiance)
        {
            hr=candidate.mIrradiance.create(device,*irradiance,*localProbes);
            if(FAILED(hr)) return hr;
            candidate.mHasIrradiance=true;
        }
        if(shadow)
        {
            hr=candidate.mShadows.create(device,*shadow,nativeShadows); if(FAILED(hr)) return hr;
            candidate.mHasShadow=true;
        }
        candidate.mVertexView={candidate.mVertices->GetGPUVirtualAddress(),static_cast<UINT>(vertexBytes),sizeof(WaterVertex)};
        candidate.mIndexView={candidate.mIndices->GetGPUVirtualAddress(),static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
        candidate.mTextures.resize(source.normalTextures().size());
        for(std::size_t index=0;index<candidate.mTextures.size();++index)
        { hr=candidate.mTextures[index].create(device,source.normalTextures()[index]); if(FAILED(hr)) return hr; }
        if(scene)
        {
            hr=candidate.mSceneTextures[0].create(device,scene->width(),scene->height(),scene->color(),4);
            if(SUCCEEDED(hr)) hr=candidate.mSceneTextures[1].create(device,scene->width(),scene->height(),scene->depth(),1);
            if(SUCCEEDED(hr)) hr=candidate.mSceneTextures[2].create(device,scene->width(),scene->height(),scene->exclusion(),1);
            if(FAILED(hr)) return hr;
            candidate.mHasScene=true; candidate.mSceneWidth=scene->width(); candidate.mSceneHeight=scene->height();
        }
        if(nativeScene) {
            candidate.mNativeScene=*nativeScene; candidate.mHasScene=true;
            candidate.mSceneWidth=nativeScene->extent().width; candidate.mSceneHeight=nativeScene->extent().height;
        }
        D3D12_DESCRIPTOR_HEAP_DESC descriptor={}; descriptor.NumDescriptors=13;
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; descriptor.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&candidate.mSrvHeap)); if(FAILED(hr)) return hr;
        descriptor.NumDescriptors=7; descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&candidate.mSamplerHeap)); if(FAILED(hr)) return hr;
        const UINT srvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        const UINT samplerStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        auto srv=candidate.mSrvHeap->GetCPUDescriptorHandleForHeapStart();
        auto sampler=candidate.mSamplerHeap->GetCPUDescriptorHandleForHeapStart();
        for(unsigned index=0;index<2;++index)
        {
            const auto& texture=candidate.mTextures[index<candidate.mTextures.size()?index:0];
            device->CreateShaderResourceView(texture.texture.Get(),&texture.srv,srv);
            auto normalSampler=texture.sampler;
            // Class2 and both native-probe providers sample without comparison.
            // Preserve the captured filter/wrap/LOD and the older C3 descriptor.
            if(class2 || nativeProbe) normalSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
            device->CreateSampler(&normalSampler,sampler); srv.ptr+=srvStep; sampler.ptr+=samplerStep;
        }
        D3D12_SAMPLER_DESC sceneSampler={};
        sceneSampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sceneSampler.AddressU=sceneSampler.AddressV=sceneSampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sceneSampler.MaxAnisotropy=1;
        sceneSampler.ComparisonFunc=(class2 || nativeProbe)?D3D12_COMPARISON_FUNC_NEVER:D3D12_COMPARISON_FUNC_ALWAYS;
        sceneSampler.MaxLOD=D3D12_FLOAT32_MAX;
        device->CreateSampler(&sceneSampler,sampler);
        sampler.ptr+=samplerStep;
        D3D12_SAMPLER_DESC shadowSampler={};
        shadowSampler.Filter=D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        shadowSampler.AddressU=shadowSampler.AddressV=shadowSampler.AddressW=
            D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        shadowSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        shadowSampler.MaxLOD=D3D12_FLOAT32_MAX;
        device->CreateSampler(&shadowSampler,sampler);
        // Probe sampling keeps its independent linear clamp sampler at s2.
        // Color/depth/exclusion have independently owned sampling at s4/s5/s6.
        const WaterSceneSampling sampling=nativeScene?nativeScene->sampling():scene?scene->sampling():WaterSceneSampling{};
        candidate.mDepthSampler=sampling.samplers[1];
        for(const auto& captured:sampling.samplers) {
            sampler.ptr+=samplerStep;
            auto descriptorState=sceneSampler;
            descriptorState.Filter=captured.filter==WaterSceneFilter::Point?
                D3D12_FILTER_MIN_MAG_MIP_POINT:D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            const auto address=[](WaterSceneAddress value) {
                return value==WaterSceneAddress::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:
                    value==WaterSceneAddress::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:
                    D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            };
            descriptorState.AddressU=address(captured.u); descriptorState.AddressV=address(captured.v);
            descriptorState.MaxLOD=0;
            device->CreateSampler(&descriptorState,sampler);
        }
        for(unsigned index=0;index<3;++index)
        {
            if(nativeScene) {
                D3D12_SHADER_RESOURCE_VIEW_DESC view={};
                const DXGI_FORMAT formats[]={DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R8_UNORM};
                view.Format=formats[index]; view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
                view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; view.Texture2D.MipLevels=1;
                // Checkpoint color/depth are not known until recording. Null
                // placeholders are replaced before any consuming command.
                device->CreateShaderResourceView(index==2?nativeScene->exclusion():nullptr,&view,srv);
            }
            else if(candidate.mHasScene)
                device->CreateShaderResourceView(candidate.mSceneTextures[index].texture.Get(),
                    &candidate.mSceneTextures[index].srv,srv);
            else
            {
                const auto& fallback=candidate.mTextures[0];
                device->CreateShaderResourceView(fallback.texture.Get(),&fallback.srv,srv);
            }
            srv.ptr+=srvStep;
        }
        if(candidate.mHasProbe)
            device->CreateShaderResourceView(candidate.mProbe.texture(),&candidate.mProbe.srv,srv);
        else
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC nullCube={};
            nullCube.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
            nullCube.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            nullCube.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBE;
            nullCube.TextureCube.MipLevels=1;
            device->CreateShaderResourceView(nullptr,&nullCube,srv);
        }
        srv.ptr+=srvStep;
        if(ordinaryProbes)
            device->CreateShaderResourceView(ordinaryProbes->localRadiance(),&ordinaryProbes->localRadianceSrv(),srv);
        else if(sourceSpatial)
            device->CreateShaderResourceView(sourceSpatial->localRadiance(),&sourceSpatial->localRadianceSrv(),srv);
        else if(candidate.mHasLocalProbes)
            device->CreateShaderResourceView(candidate.mLocalProbes.texture(),
                &candidate.mLocalProbes.srv,srv);
        else
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC nullArray={};
            nullArray.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
            nullArray.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            nullArray.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
            nullArray.TextureCubeArray.MipLevels=1; nullArray.TextureCubeArray.NumCubes=1;
            device->CreateShaderResourceView(nullptr,&nullArray,srv);
        }
        srv.ptr+=srvStep;
        if(candidate.mHasProbeVolume)
            device->CreateShaderResourceView(candidate.mProbeVolume.buffer(),
                &candidate.mProbeVolume.srv,srv);
        else
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC nullBuffer={};
            nullBuffer.Format=DXGI_FORMAT_R32_TYPELESS;
            nullBuffer.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            nullBuffer.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
            nullBuffer.Buffer.NumElements=4; nullBuffer.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW;
            device->CreateShaderResourceView(nullptr,&nullBuffer,srv);
        }
        srv.ptr+=srvStep;
        if(ordinaryProbes)
            device->CreateShaderResourceView(ordinaryProbes->irradiance(),&ordinaryProbes->irradianceSrv(),srv);
        else if(sourceSpatial)
            device->CreateShaderResourceView(sourceSpatial->irradiance(),&sourceSpatial->irradianceSrv(),srv);
        else if(candidate.mNativeIrradiance.valid())
        {
            const auto view=candidate.mNativeIrradiance.arraySrv();
            device->CreateShaderResourceView(candidate.mNativeIrradiance.resource(),&view,srv);
        }
        else if(candidate.mHasIrradiance)
            device->CreateShaderResourceView(candidate.mIrradiance.texture(),
                &candidate.mIrradiance.srv,srv);
        else
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC nullArray={};
            nullArray.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
            nullArray.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            nullArray.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
            nullArray.TextureCubeArray.MipLevels=1; nullArray.TextureCubeArray.NumCubes=1;
            device->CreateShaderResourceView(nullptr,&nullArray,srv);
        }
        srv.ptr+=srvStep;
        for(std::size_t index=0;index<4;++index)
        {
            if(candidate.mHasShadow)
                device->CreateShaderResourceView(candidate.mShadows.texture(index),
                    &candidate.mShadows.srv(index),srv);
            else
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC nullShadow={};
                nullShadow.Format=DXGI_FORMAT_R32_FLOAT;
                nullShadow.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                nullShadow.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
                nullShadow.Texture2D.MipLevels=1;
                device->CreateShaderResourceView(nullptr,&nullShadow,srv);
            }
            srv.ptr+=srvStep;
        }
        candidate.mDraws=source.draws(); candidate.mIdentity=source.identity();
        *this=std::move(candidate); return S_OK;
    }
    bool recordUploads(ID3D12GraphicsCommandList* list)
    {
        if(!ready() || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            (nativeSceneInputs() && !mNativeScene.bound())) return false;
        if(mSourceSpatial)
        {
            Com<ID3D12Device> device;
            if(FAILED(mVertices->GetDevice(IID_PPV_ARGS(&device))) ||
                !mSourceSpatial->validFor(device.Get(),list,mIdentity.frame))return false;
        }
        if(mOrdinaryProbes && !mOrdinaryProbes->ensureRecorded(list))return false;
        if(!mUploaded)
        {
            for(auto& texture:mTextures) if(!texture.record(list)) return false;
            if(mHasScene && !nativeSceneInputs()) for(auto& texture:mSceneTextures) if(!texture.record(list)) return false;
            if(mHasProbe && !mProbe.record(list)) return false;
            if(mHasLocalProbes && !mSourceSpatial && !mOrdinaryProbes && !mLocalProbes.record(list)) return false;
            if(mHasIrradiance && !mSourceSpatial && !mOrdinaryProbes && !mNativeIrradiance.valid() && !mIrradiance.record(list)) return false;
            if(mHasShadow && !mShadows.record(list)) return false;
            mUploaded=true;
        }
        list->IASetVertexBuffers(0,1,&mVertexView); list->IASetIndexBuffer(&mIndexView);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); return true;
    }
    void retireUploads()
    {
        if(!mUploaded) return;
        for(auto& texture:mTextures) texture.staging.Reset();
        if(mHasScene && !nativeSceneInputs()) for(auto& texture:mSceneTextures) texture.staging.Reset();
        if(mHasProbe) mProbe.retire();
        if(mHasLocalProbes && !mSourceSpatial && !mOrdinaryProbes) mLocalProbes.retire();
        if(mHasIrradiance && !mSourceSpatial && !mOrdinaryProbes && !mNativeIrradiance.valid()) mIrradiance.retire();
        if(mHasShadow) mShadows.retire();
    }
};
}
