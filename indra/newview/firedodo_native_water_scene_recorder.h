// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_scene_recording.h"
#include "firedodo_native_water_scene_inputs.h"
#include "firedodo_native_water_resources.h"
#include "firedodo_native_water_pipeline.h"
#include "firedodo_native_terrain_targets.h"
#include "firedodo_native_water_term_targets.h"
#include "firedodo_native_water_exclusion_scene.h"
#include "firedodo_native_water_haze_scene.h"
#include "firedodo_water_draw_constants.h"

#include <memory>
#include <new>

namespace firedodo_native
{
// The production water pipeline continued on the scene caller's list. This
// single-use owner retains geometry/uniforms, all sampled images/descriptors,
// the native mask producer and output generation until caller retirement.
class NativeWaterSceneRecorder final : public WaterSceneRecording
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Device> mDevice;
    NativeWaterSceneInputs mInputs;
    WaterSnapshot mSource;
    WaterFrameView mView;
    WaterResourceSet mResources;
    WaterGraphicsPipeline mPipeline;
    TerrainTargetSet mTargets;
    WaterTermTargets mTerms;
    std::shared_ptr<WaterExclusionRenderer> mExclusion;
    std::shared_ptr<WaterHazeRenderer> mHaze;
    Com<ID3D12GraphicsCommandList> mOpaqueList;
    Com<ID3D12Resource> mOpaqueColor,mOpaqueDepth;
    float mInputMode=2.f;
    bool mReady=false,mAttempted=false,mRecorded=false,mTermDiagnostics=false;
    bool mOpaqueAttempted=false,mOpaqueRecorded=false;

    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER b={}; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after}; list->ResourceBarrier(1,&b);
    }
    bool outputAliases(ID3D12Resource* resource) const
    {
        for(unsigned i=0;i<mTargets.planes();++i) if(mTargets.resource(i)==resource) return true;
        if(mTermDiagnostics) for(unsigned i=0;i<WaterTermTargets::planeCount;++i)
            if(mTerms.resource(i)==resource) return true;
        return false;
    }
public:
    NativeWaterSceneRecorder()=default;
    NativeWaterSceneRecorder(const NativeWaterSceneRecorder&)=delete;
    NativeWaterSceneRecorder& operator=(const NativeWaterSceneRecorder&)=delete;
    NativeWaterSceneRecorder(NativeWaterSceneRecorder&&)=default;
    NativeWaterSceneRecorder& operator=(NativeWaterSceneRecorder&&)=default;

    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,
        const WaterSnapshot& source,const WaterFrameView& view,const NativeWaterSceneInputs& inputs,
        std::string* diagnostics=nullptr,const WaterLightingSnapshot* lighting=nullptr,
        const WaterProbeSnapshot* probe=nullptr,const WaterProbeArraySnapshot* localProbes=nullptr,
        const WaterProbeVolumeSnapshot* probeVolume=nullptr,bool probeParallax=false,
        const WaterIrradianceArraySnapshot* irradiance=nullptr,const WaterShadowSnapshot* shadow=nullptr,
        bool contactShadow=false,const DirectionalShadowRenderer* nativeShadows=nullptr,
        std::shared_ptr<WaterExclusionRenderer> exclusion=nullptr,bool termDiagnostics=false,
        std::shared_ptr<WaterHazeRenderer> haze=nullptr,
        const ReflectionProbeGpuSourceInputs* nativeDefaults=nullptr,
        const WaterSourceCamera* sourceCamera=nullptr,
        const ReflectionProbeGpuSourceInputs* ordinaryNativeDefaults=nullptr,
        std::shared_ptr<const NativeSpatialProbeBinding> sourceSpatial={},
        ID3D12GraphicsCommandList* sourceList=nullptr,
        std::shared_ptr<NativeOrdinaryProbeResources> ordinaryProbes={})
    {
        if(diagnostics) diagnostics->clear();
        if(mReady || mAttempted) return E_UNEXPECTED;
        const bool underwater=source.parameters().underwater;
        const bool class2=lighting && lighting->policy().class2CpuSky;
        if(ordinaryProbes && (nativeDefaults || ordinaryNativeDefaults || sourceSpatial || sourceList || sourceCamera))return E_INVALIDARG;
        const bool spatialSource=static_cast<bool>(sourceSpatial);
        const bool anySpatial=spatialSource || ordinaryProbes;
        const bool probeSource=nativeDefaults!=nullptr || spatialSource;
        const bool ordinaryProbe=ordinaryNativeDefaults!=nullptr || ordinaryProbes;
        if((probeSource && ordinaryProbe) || (spatialSource && nativeDefaults))return E_INVALIDARG;
        if(probeSource ? (!sourceCamera || !sourceCamera->matches(source.identity().frame,source.identity().revision) ||
            underwater) : sourceCamera!=nullptr)return E_INVALIDARG;
        if(sourceCamera)for(const auto& matrices:view.matrices)
            if(!matrices.glClipCaptured || !sourceCamera->matchesDraw(matrices.modelView,matrices.glModelViewProjection))
                return E_INVALIDARG;
        if(probeSource && (!(spatialSource?sourceSpatial->defaultInputs():*nativeDefaults).matchesDevice(device) || !inputs.probeCheckpoint() ||
            !lighting || class2 || probe || irradiance || shadow || nativeShadows || contactShadow || haze ||
            !probeParallax || (spatialSource?(localProbes || probeVolume || !sourceList ||
                !sourceSpatial->validFor(device,sourceList,source.identity().frame) ||
                source.parameters().productionProbeLevel<1 || source.parameters().productionProbeLevel>3):
                (!localProbes || !localProbes->cubes().empty() || !probeVolume ||
                    source.parameters().productionProbeLevel!=0))))return E_INVALIDARG;
        // Ordinary native publications retain the main-camera shadow/optics
        // path. The underside shader returns before sampling probes; ordinary
        // underwater callers keep this argument null and use the old path.
        if(ordinaryProbe && (!(ordinaryProbes?ordinaryProbes->defaultInputs():*ordinaryNativeDefaults).matchesDevice(device) || inputs.probeCheckpoint() ||
            underwater || !lighting || class2 || probe || irradiance ||
            (ordinaryProbes?(localProbes || probeVolume || !ordinaryProbes->validFor(device,source.identity().frame)):
                (!localProbes || !localProbes->cubes().empty() || !probeVolume)) || !probeParallax))return E_INVALIDARG;
        if(!device || !config.valid() || config.targets()!=3 ||
            config.layout!=CloudTargetLayout::ViewerHDR || config.format(0)!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
            !source.ready() ||
            !source.parameters().productionOptics || !view.valid(source.draws().size()) ||
            view.clear[3]!=0.f ||
            !inputs.matchesDevice(device) || inputs.frame()!=source.identity().frame ||
            inputs.revision()!=source.identity().revision || inputs.extent().width!=view.width ||
            inputs.extent().height!=view.height || inputs.bound() ||
            inputs.sampling().depthUnused!=underwater ||
            (probe && !lighting) || (localProbes && !probe && !probeSource && !ordinaryProbe) || (probeVolume && !localProbes) ||
            (probeParallax && !probeVolume && !anySpatial) || (irradiance && !probeParallax) ||
            (!underwater && !probeSource && (!shadow || (!irradiance && !ordinaryProbe && !class2) || shadow->hasDepth() || !nativeShadows)) ||
            (underwater && !probeSource && (lighting || probe || localProbes || probeVolume || probeParallax ||
                irradiance || shadow || contactShadow || nativeShadows || termDiagnostics)) ||
            (contactShadow && (!shadow || !shadow->contactShadows())) ||
            (source.parameters().productionLighting && (!lighting || !lighting->hasProductionAtmosphere())) ||
            (source.parameters().productionProbeSelection && !class2 && ((!probeVolume && !anySpatial) || !probeParallax)) ||
            (source.parameters().comparisonColorPrecision!=WaterColorPrecision::Unspecified &&
                config.format(0)!=waterColorFormat(source.parameters().comparisonColorPrecision)) ||
            !waterShadowInputsValid(device,shadow,nativeShadows)) return E_INVALIDARG;
        if(exclusion && (!exclusion->ready() || exclusion->recorded() || !exclusion->matchesDevice(device) ||
            exclusion->frame()!=source.identity().frame || exclusion->extent().width!=inputs.checkpointExtent().width ||
            exclusion->extent().height!=inputs.checkpointExtent().height || exclusion->texture()!=inputs.exclusion())) return E_INVALIDARG;
        if(haze && (!exclusion || !haze->ready() || haze->recorded() || !haze->matchesDevice(device) ||
            haze->frame()!=source.identity().frame || haze->extent().width!=view.width ||
            haze->extent().height!=view.height)) return E_INVALIDARG;
        try {
            NativeWaterSceneRecorder candidate;
            candidate.mDevice=device; candidate.mInputs=inputs; candidate.mSource=source;
            candidate.mView=view; candidate.mExclusion=std::move(exclusion); candidate.mHaze=std::move(haze);
            HRESULT hr=candidate.mResources.create(device,source,nullptr,lighting,probe,localProbes,
                probeVolume,irradiance,shadow,nativeShadows,&inputs,nativeDefaults,sourceCamera,ordinaryNativeDefaults,sourceSpatial,sourceList,ordinaryProbes);
            if(FAILED(hr)) return hr;
            hr=candidate.mPipeline.createResolvedCoverage(device,config,diagnostics,true,&inputs.sampling(),termDiagnostics,class2);
            if(FAILED(hr)) return hr;
            hr=candidate.mTargets.prepare(device,config,view.width,view.height,
                DXGI_FORMAT_D32_FLOAT,!underwater?&view.clear:nullptr);
            if(FAILED(hr)) return hr;
            if(termDiagnostics) {
                bool fresh=false; hr=candidate.mTerms.prepare(device,candidate.mTargets,view.width,view.height,fresh);
                if(FAILED(hr)) return hr;
            }
            candidate.mTermDiagnostics=termDiagnostics;
            if(lighting) candidate.mInputMode=3.f;
            if(probe) candidate.mInputMode=4.f;
            if(localProbes) candidate.mInputMode=5.f;
            if(probeVolume) candidate.mInputMode=6.f;
            if(probeParallax) candidate.mInputMode=7.f;
            if(irradiance) candidate.mInputMode=8.f;
            if(!underwater) candidate.mInputMode=contactShadow?10.f:9.f;
            // Explicit cube-source mode: stock cube_snapshot bypasses shadow
            // sampling, while default sphere/parallax and phase scales remain.
            if(probeSource)candidate.mInputMode=11.f;
            candidate.mReady=true; *this=std::move(candidate); return S_OK;
        } catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
    }
    bool ready() const override { return mReady && !mAttempted && (!mOpaqueAttempted || mOpaqueRecorded); }
    bool recorded() const override { return mRecorded; }
    bool matchesDevice(ID3D12Device* device) const override { return mInputs.matchesDevice(device); }
    Id frame() const override { return mInputs.frame(); }
    Extent extent() const override { return mInputs.extent(); }
    ID3D12Resource* outputColor() const override { return mReady?mTargets.resource(0):nullptr; }
    ID3D12Resource* outputDepth() const override { return mReady?mTargets.depth():nullptr; }
    ID3D12Resource* outputCoverage() const override
    { return mReady && mSource.parameters().underwater?mTargets.resource(1):nullptr; }
    bool preservesSceneAlpha() const override { return mReady && mSource.parameters().underwater; }
    ID3D12Resource* output(unsigned index) const { return mReady && index<3?mTargets.resource(index):nullptr; }
    ID3D12Resource* termOutput(unsigned index) const { return mReady && mTermDiagnostics?mTerms.resource(index):nullptr; }
    unsigned sceneUploadCount() const { return mResources.sceneUploadCount(); }
    bool nativeDefaultProbes() const { return mResources.nativeDefaultProbes(); }
    unsigned defaultProbeUploadCount() const { return mResources.defaultProbeUploadCount(); }
    bool nativeDirectionalShadows() const { return mResources.nativeDirectionalShadows(); }
    unsigned shadowDepthUploadCount() const { return mResources.shadowDepthUploadCount(); }
    bool opaqueHazeRecorded() const { return mOpaqueRecorded; }

    HRESULT preflight(ID3D12Resource* color,ID3D12Resource* depth) const override
    {
        if(!ready() || mRecorded || outputAliases(color) || outputAliases(depth) ||
            outputAliases(mInputs.exclusion())) return E_INVALIDARG;
        const HRESULT hr=mResources.preflightNativeScene(mDevice.Get(),color,depth); if(FAILED(hr)) return hr;
        if(mExclusion) {
            auto* maskDepth=mExclusion->depthOutput();
            if(!mExclusion->ready() || mExclusion->recorded()!=mOpaqueRecorded || !mExclusion->matchesDevice(mDevice.Get()) ||
                mExclusion->frame()!=frame() || mExclusion->texture()!=mInputs.exclusion() ||
                maskDepth==color || maskDepth==depth || outputAliases(maskDepth) ||
                mResources.shadowInputAliases(maskDepth) || mResources.probeInputAliases(maskDepth)) return E_INVALIDARG;
        }
        if(mHaze) {
            if(!mHaze->ready() || mHaze->recorded()!=mOpaqueRecorded || !mHaze->matchesDevice(mDevice.Get()) ||
                mHaze->frame()!=frame() || mHaze->extent().width!=extent().width ||
                mHaze->extent().height!=extent().height) return E_INVALIDARG;
            if(mOpaqueRecorded) {
                if(!mOpaqueList || color!=mOpaqueColor.Get() || depth!=mOpaqueDepth.Get()) return E_INVALIDARG;
            } else {
                const HRESULT hazeCheck=mHaze->preflight(color,depth,mInputs.exclusion()); if(FAILED(hazeCheck)) return hazeCheck;
            }
        }
        for(unsigned i=0;i<mTargets.planes();++i)
            if(mResources.shadowInputAliases(mTargets.resource(i)) ||
                mResources.probeInputAliases(mTargets.resource(i))) return E_INVALIDARG;
        if(mTermDiagnostics) for(unsigned i=0;i<WaterTermTargets::planeCount;++i)
            if(mResources.shadowInputAliases(mTerms.resource(i)) ||
                mResources.probeInputAliases(mTerms.resource(i))) return E_INVALIDARG;
        return S_OK;
    }
    HRESULT recordOpaqueHaze(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        unsigned width,unsigned height) override
    {
        // Old no-haze users retain the original once-only optical path.
        if(!mHaze) return S_OK;
        if(mOpaqueAttempted || mOpaqueRecorded || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            width!=extent().width || height!=extent().height) return E_INVALIDARG;
        Com<ID3D12Device> listDevice;
        HRESULT hr=list->GetDevice(IID_PPV_ARGS(&listDevice)); if(FAILED(hr)) return hr;
        if(!matchesDevice(listDevice.Get())) return E_INVALIDARG;
        hr=preflight(color,depth); if(FAILED(hr)) return hr;
        hr=mResources.bindNativeScene(mDevice.Get(),color,depth); if(FAILED(hr)) return hr;
        hr=mInputs.bind(mDevice.Get(),color,depth); if(FAILED(hr)) return hr;
        mOpaqueAttempted=true;
        // The same owned mask is recorded before fog, then reused only by
        // this exact list/source generation after forward alpha has run.
        hr=mExclusion->record(list); if(FAILED(hr)) return hr;
        hr=mHaze->record(list,color,depth,mInputs.exclusion(),width,height); if(FAILED(hr)) return hr;
        mOpaqueList=list; mOpaqueColor=color; mOpaqueDepth=depth; mOpaqueRecorded=true;
        return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        unsigned width,unsigned height) override
    {
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            width!=extent().width || height!=extent().height ||
            (mHaze && (!mOpaqueRecorded || mOpaqueList.Get()!=list))) return E_INVALIDARG;
        Com<ID3D12Device> listDevice;
        HRESULT hr=list->GetDevice(IID_PPV_ARGS(&listDevice)); if(FAILED(hr)) return hr;
        if(!matchesDevice(listDevice.Get())) return E_INVALIDARG;
        hr=preflight(color,depth); if(FAILED(hr)) return hr;
        // Binding only writes this unsubmitted descriptor generation. All
        // caller errors above remain retryable and issue no GPU commands.
        hr=mResources.bindNativeScene(mDevice.Get(),color,depth); if(FAILED(hr)) return hr;
        hr=mInputs.bind(mDevice.Get(),color,depth); if(FAILED(hr)) return hr;
        mAttempted=true;
        if(mExclusion && !mOpaqueRecorded) {
            hr=mExclusion->record(list); if(FAILED(hr)) return hr;
        }
        if(!mResources.recordUploads(list)) return E_UNEXPECTED;
        transition(list,color,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(list,depth,D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        D3D12_CPU_DESCRIPTOR_HANDLE handles[WaterTermTargets::targetCount]={};
        for(unsigned i=0;i<3;++i) {
            handles[i]=mTargets.rtv(i);
            const float uncovered[4]={};
            list->ClearRenderTargetView(handles[i],mSource.parameters().underwater && i==1?
                uncovered:mView.clear.data(),0,nullptr);
        }
        if(mTermDiagnostics) for(unsigned i=0;i<WaterTermTargets::targetCount;++i) handles[i]=mTerms.rtv(i);
        if(mTermDiagnostics) for(unsigned i=0;i<WaterTermTargets::planeCount;++i) {
            const float clear[4]={}; list->ClearRenderTargetView(handles[i+3],clear,0,nullptr);
        }
        const auto dsv=mTargets.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
        list->OMSetRenderTargets(mTermDiagnostics?WaterTermTargets::targetCount:3,handles,FALSE,&dsv);
        list->SetPipelineState(mPipeline.pipeline()); list->SetGraphicsRootSignature(mPipeline.root());
        ID3D12DescriptorHeap* heaps[]={mResources.srvHeap(),mResources.samplerHeap()}; list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootDescriptorTable(WaterGraphicsPipeline::textureRoot,mResources.srv());
        list->SetGraphicsRootDescriptorTable(WaterGraphicsPipeline::samplerRoot,mResources.sampler());
        list->SetGraphicsRootConstantBufferView(WaterGraphicsPipeline::lightingRoot,mResources.lightingAddress());
        const D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
        const D3D12_RECT scissor={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        // The mask pass changed IA state, so the water resource binding is
        // established after it. The same bank is used by standalone water.
        for(std::size_t i=0;i<mResources.draws().size();++i) {
            const auto constants=waterDrawConstants(mView.matrices[i],mSource.parameters(),width,height,mInputMode);
            list->SetGraphicsRoot32BitConstants(WaterGraphicsPipeline::constantRoot,
                WaterGraphicsPipeline::constantWords,constants.data(),0);
            const auto& draw=mResources.draws()[i]; list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        for(unsigned i=0;i<mTargets.planes();++i)
            transition(list,mTargets.resource(i),i==3?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,
                D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(mTermDiagnostics) for(unsigned i=0;i<WaterTermTargets::planeCount;++i)
            transition(list,mTerms.resource(i),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,color,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(list,depth,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
        mRecorded=true; return S_OK;
    }
};
}
