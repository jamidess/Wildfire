// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Exact source post-deferred fullbright/shiny/emboss sequence on one list.
#pragma once
#include "firedodo_native_probe_source_limits.h"

#include "firedodo_native_probe_fullbright_scene.h"
#include "firedodo_native_probe_fullbright_shiny_scene.h"
#include "firedodo_native_post_bump_sequence.h"

namespace firedodo_native
{
struct ProbePostBumpSceneBatch
{
    bool observed=false;
    PostBumpSnapshot geometry;
    GrassFrameView view;
};

inline HRESULT validateProbePostBumpSceneBatch(const ProbePostBumpSceneBatch& batch,
    Frame frame,Extent extent,std::string* diagnostics=nullptr)
{
    if(diagnostics)diagnostics->clear();
    const auto fail=[&](const char* reason){if(diagnostics)*diagnostics=reason;return E_INVALIDARG;};
    if(!frame.valid() || frame.number==invalidCompletion || !extent.valid() || !batch.observed)
        return fail("probe-post-bump-frame-extent-observation");
    if(probePostBumpSourceInputEmpty(batch.geometry,batch.view))return S_OK;
    if(!probePostBumpSourceGeometryValid(batch.geometry,batch.view,frame.number,extent))
        return fail("probe-post-bump-source-frame-view-order");
    std::size_t bytes=0;constexpr std::size_t limit=ProbeSourcePayloadLimits::maxFaceBytes;
    SharedMipChargeTracker mipTracker;
    const auto charge=[&](std::size_t count,std::size_t stride=1) {
        if(!stride || bytes>limit || count>(limit-bytes)/stride)return false;bytes+=count*stride;return true;
    };
    if(!charge(batch.geometry.vertices().size(),sizeof(PostBumpVertex)) ||
        !charge(batch.geometry.indices().size(),sizeof(std::uint32_t)) ||
        !charge(batch.geometry.draws().size(),sizeof(PostBumpDraw)) ||
        !charge(batch.geometry.states().size(),sizeof(PostBumpDrawState)) ||
        !charge(batch.geometry.samplerTextureIndices().size(),sizeof(std::uint32_t)))
        return fail("probe-post-bump-payload-limit");
    for(const auto& texture:batch.geometry.textures())
    {
        if(texture.role!=SkyTextureRole::Environment || texture.validate()!=SkyTextureCheck::Ready)
            return fail("probe-post-bump-original-texture");
        for(const auto& mip:texture.mips)if(!mipTracker.charge(mip.bytes,charge))return fail("probe-post-bump-payload-limit");
    }
    for(const auto& pose:batch.view.matrices)
        if(!charge(1,sizeof(pose)) || !charge(pose.skin.joints.size(),sizeof(std::array<float,12>)))
            return fail("probe-post-bump-payload-limit");
    return S_OK;
}

// Every original owner and all its uploads are prepared before any post draw.
// The shared canonical sequence validates every target first, then records:
// base, static shiny, static emboss, rigged shiny, rigged emboss, mask.
// The producer owns submission/retirement and retains this object on failure.
class ProbeBumpPostSceneFrame
{
    template<class T>using Com=Microsoft::WRL::ComPtr<T>;
    std::vector<ProbeFullbrightSceneBatch> mFullbrightBatches;
    ProbeFullbrightShinySceneBatch mShinyBatch;
    ProbePostBumpSceneBatch mPostBumpBatch;
    std::array<std::unique_ptr<FullbrightSceneRecorder>,2> mFullbright;
    std::unique_ptr<FullbrightShinySceneRecorder> mShiny;
    std::unique_ptr<PostBumpSceneRecorder> mPostBump;
    std::unique_ptr<PostDeferredBumpSequence> mSequence;
    std::shared_ptr<const NativeSpatialProbeBinding> mBinding;
    Com<IUnknown> mDevice;
    Com<ID3D12GraphicsCommandList> mList;
    Com<ID3D12Resource> mColor,mDepth;
    Frame mFrame;Extent mExtent;
    std::size_t mDraws=0;
    bool mCreateAttempted=false,mCreated=false,mRecordAttempted=false,mRecorded=false;
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
    bool sameDevice(ID3D12DeviceChild* child) const
    {
        Com<ID3D12Device> device;Com<IUnknown> identity;
        return child && SUCCEEDED(child->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device.As(&identity)) && identity.Get()==mDevice.Get();
    }
    static HRESULT fail(HRESULT hr,const char* reason,std::string* diagnostics)
    {if(diagnostics)*diagnostics=reason;return hr;}
public:
    static constexpr D3D12_RESOURCE_STATES depthReadState=static_cast<D3D12_RESOURCE_STATES>(
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    ProbeBumpPostSceneFrame()=default;
    ProbeBumpPostSceneFrame(const ProbeBumpPostSceneFrame&)=delete;
    ProbeBumpPostSceneFrame& operator=(const ProbeBumpPostSceneFrame&)=delete;
    HRESULT create(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const std::vector<ProbeFullbrightSceneBatch>& fullbright,const ProbeFullbrightShinySceneBatch& shiny,
        const ProbePostBumpSceneBatch& postBump,Frame frame,Extent extent,
        const TerrainPbrLightingSnapshot& pbr,std::shared_ptr<const NativeSpatialProbeBinding> binding,
        std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();
        if(mCreateAttempted)return fail(E_UNEXPECTED,"probe-bump-post-create-already-attempted",diagnostics);
        mCreateAttempted=true;
        HRESULT hr=validateProbeFullbrightSceneBatches(fullbright,frame,extent,diagnostics);if(FAILED(hr))return hr;
        hr=validateProbeFullbrightShinySceneBatch(shiny,frame,extent,diagnostics);if(FAILED(hr))return hr;
        hr=validateProbePostBumpSceneBatch(postBump,frame,extent,diagnostics);if(FAILED(hr))return hr;
        if(!device || !binding || !binding->validFor(device,list,frame.number))
            return fail(E_INVALIDARG,"probe-bump-post-native-bank-scope",diagnostics);
        const auto metadata=binding->defaultInputs().metadata();
        const auto& volume=binding->snapshot();const auto& global=volume.volume().influences()[0];
        if(!pbr.validFor(frame.number,&metadata,true) || !pbr.probesEnabled || pbr.class2CpuSky ||
            (shiny.geometry.ready() && shiny.environmentTransform!=pbr.environmentTransform) ||
            pbr.environmentTransform!=volume.environmentTransform() || pbr.maxProbeLod!=binding->maxProbeLod() ||
            pbr.radianceScale!=global.parameters[1] || pbr.irradianceScale!=global.parameters[0] ||
            pbr.defaultProbeRadius!=global.sphere[3] ||
            !std::equal(pbr.defaultProbeCenterEye.begin(),pbr.defaultProbeCenterEye.end(),global.sphere.begin()))
            return fail(E_INVALIDARG,"probe-bump-post-native-bank-metadata",diagnostics);
        const GrassFrameView* firstView=nullptr;
        const auto clearMatches=[&](bool ready,const GrassFrameView& view) {
            if(!ready)return true;
            if(firstView && firstView->clear!=view.clear)return false;
            if(!firstView)firstView=&view;return true;
        };
        for(const auto& batch:fullbright)if(!clearMatches(batch.geometry.ready(),batch.view))
            return fail(E_INVALIDARG,"probe-bump-post-clear",diagnostics);
        if(!clearMatches(shiny.geometry.ready(),shiny.view) || !clearMatches(postBump.geometry.ready(),postBump.view))
            return fail(E_INVALIDARG,"probe-bump-post-clear",diagnostics);
        try
        {
            hr=device->QueryInterface(IID_PPV_ARGS(&mDevice));if(FAILED(hr))return hr;
            mFullbrightBatches=fullbright;mShinyBatch=shiny;mPostBumpBatch=postBump;
            mFrame=frame;mExtent=extent;mBinding=std::move(binding);mList=list;
            for(unsigned index=0;index<mFullbright.size();++index)
            {
                const auto& batch=mFullbrightBatches[index];if(!batch.geometry.ready())continue;
                mFullbright[index]=std::make_unique<FullbrightSceneRecorder>();
                hr=mFullbright[index]->create(device,batch.geometry,batch.view,diagnostics);if(FAILED(hr))return hr;
                mDraws+=batch.geometry.draws().size();
            }
            if(mShinyBatch.geometry.ready())
            {
                mShiny=std::make_unique<FullbrightShinySceneRecorder>();
                hr=mShiny->create(device,mShinyBatch.geometry,mShinyBatch.view,diagnostics,
                    &pbr,nullptr,nullptr,mBinding,list);if(FAILED(hr))return hr;
                mDraws+=mShinyBatch.geometry.geometry().draws().size();
            }
            if(mPostBumpBatch.geometry.ready())
            {
                mPostBump=std::make_unique<PostBumpSceneRecorder>();
                hr=mPostBump->create(device,mPostBumpBatch.geometry,mPostBumpBatch.view,diagnostics);if(FAILED(hr))return hr;
                mDraws+=mPostBumpBatch.geometry.draws().size();
            }
            if(mDraws)
            {
                mSequence=std::make_unique<PostDeferredBumpSequence>();
                hr=mSequence->create(mShiny.get(),mPostBump.get(),mFullbright[0].get(),mFullbright[1].get());
                if(FAILED(hr))return fail(hr,"probe-bump-post-sequence-create",diagnostics);
            }
            mCreated=true;return S_OK;
        }
        catch(const std::bad_alloc&){return fail(E_OUTOFMEMORY,"probe-bump-post-allocation",diagnostics);}
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();
        if(!mCreated || mRecordAttempted)return fail(E_UNEXPECTED,"probe-bump-post-record-state",diagnostics);
        mRecordAttempted=true;
        Com<ID3D12Device> device;
        if(!list || list!=mList.Get() || FAILED(list->GetDevice(IID_PPV_ARGS(&device))) ||
            !mBinding->validFor(device.Get(),list,mFrame.number) || !color || !depth || color==depth ||
            !sameDevice(color) || !sameDevice(depth) || mBinding->aliases(color) || mBinding->aliases(depth))
            return fail(E_INVALIDARG,"probe-bump-post-target-scope",diagnostics);
        const auto extentMatches=[&](const D3D12_RESOURCE_DESC& desc) {
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Width==mExtent.width &&
                desc.Height==mExtent.height && desc.DepthOrArraySize==1 && desc.MipLevels==1 &&
                desc.SampleDesc.Count==1 && !desc.SampleDesc.Quality && !(desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
        };
        const auto colorDesc=color->GetDesc(),depthDesc=depth->GetDesc();
        if(!extentMatches(colorDesc) || !extentMatches(depthDesc) || colorDesc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
            !(colorDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
            (depthDesc.Format!=DXGI_FORMAT_D32_FLOAT && depthDesc.Format!=DXGI_FORMAT_R32_TYPELESS) ||
            !(depthDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL))
            return fail(E_INVALIDARG,"probe-bump-post-target-contract",diagnostics);
        // Validate every owner before either boundary changes or the base run.
        for(const auto& owner:mFullbright)if(owner)
        {
            const HRESULT hr=owner->validateRecordTargets(list,color,depth,mExtent.width,mExtent.height);
            if(FAILED(hr))return fail(hr,"probe-bump-post-fullbright-targets",diagnostics);
        }
        if(mShiny)
        {
            const HRESULT hr=mShiny->validateRecordTargets(list,color,depth,mExtent.width,mExtent.height);
            if(FAILED(hr))return fail(hr,"probe-bump-post-shiny-targets",diagnostics);
        }
        if(mPostBump)
        {
            const HRESULT hr=mPostBump->validateRecordTargets(list,color,depth,mExtent.width,mExtent.height);
            if(FAILED(hr))return fail(hr,"probe-bump-post-emboss-targets",diagnostics);
        }
        mColor=color;mDepth=depth;
        if(!mSequence){mRecorded=true;return S_OK;}
        transition(list,color,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(list,depth,depthReadState,D3D12_RESOURCE_STATE_DEPTH_WRITE);
        const HRESULT hr=mSequence->record(list,color,depth,mExtent.width,mExtent.height);
        transition(list,depth,D3D12_RESOURCE_STATE_DEPTH_WRITE,depthReadState);
        transition(list,color,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(FAILED(hr))return fail(hr,"probe-bump-post-caller-list-record",diagnostics);
        mRecorded=true;return S_OK;
    }
    bool ready() const {return mCreated;}
    bool recorded() const {return mRecorded;}
    std::size_t drawCount() const {return mCreated?mDraws:0;}
    unsigned defaultProbeUploadCount() const {return mCreated&&mShiny?mShiny->defaultProbeUploadCount():0;}
    const std::vector<ProbeFullbrightSceneBatch>& fullbrightBatches() const {return mFullbrightBatches;}
    const ProbeFullbrightShinySceneBatch& shinyBatch() const {return mShinyBatch;}
    const ProbePostBumpSceneBatch& postBumpBatch() const {return mPostBumpBatch;}
    const Frame& frame() const {return mFrame;}
    Extent extent() const {return mExtent;}
};
}
