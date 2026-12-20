// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native-only source feedback for the ordinary fullbright-shiny post pool.
#pragma once
#include "firedodo_native_probe_source_limits.h"

#include "firedodo_native_fullbright_shiny_scene.h"

namespace firedodo_native
{
struct ProbeFullbrightShinySceneBatch
{
    bool observed=false;
    FullbrightShinySnapshot geometry;
    GrassFrameView view;
    std::array<float,9> environmentTransform{};
};

inline HRESULT validateProbeFullbrightShinySceneBatch(const ProbeFullbrightShinySceneBatch& batch,
    Frame frame,Extent extent,std::string* diagnostics=nullptr)
{
    if(diagnostics)diagnostics->clear();
    const auto fail=[&](const char* reason) {
        if(diagnostics)*diagnostics=reason;return E_INVALIDARG;
    };
    if(!frame.valid() || frame.number==invalidCompletion || !extent.valid() || !batch.observed)
        return fail("probe-fullbright-shiny-frame-extent-observation");
    if(probeFullbrightShinySourceInputEmpty(batch.geometry,batch.view))
        return batch.environmentTransform==std::array<float,9>{}?S_OK:
            fail("probe-fullbright-shiny-empty-environment");
    if(!probeFullbrightShinySourceGeometryValid(batch.geometry,batch.view,frame.number,extent))
        return fail("probe-fullbright-shiny-source-frame-view-state");
    for(const float value:batch.environmentTransform)
        if(!std::isfinite(value))return fail("probe-fullbright-shiny-environment-transform");
    const auto& geometry=batch.geometry.geometry();
    std::size_t bytes=0;constexpr std::size_t limit=ProbeSourcePayloadLimits::maxFaceBytes;
    SharedMipChargeTracker mipTracker;
    const auto charge=[&](std::size_t count,std::size_t stride=1) {
        if(!stride || bytes>limit || count>(limit-bytes)/stride)return false;bytes+=count*stride;return true;
    };
    if(!charge(geometry.vertices().size(),sizeof(GrassVertex)) ||
        !charge(geometry.indices().size(),sizeof(std::uint32_t)) ||
        !charge(geometry.draws().size(),sizeof(GrassDraw)) ||
        !charge(batch.geometry.states().size(),sizeof(FullbrightShinyDrawState)))
        return fail("probe-fullbright-shiny-payload-limit");
    for(const auto& texture:geometry.textures())
    {
        if(texture.role!=SkyTextureRole::Environment || texture.validate()!=SkyTextureCheck::Ready)
            return fail("probe-fullbright-shiny-original-texture");
        for(const auto& mip:texture.mips)
            if(!mipTracker.charge(mip.bytes,charge))return fail("probe-fullbright-shiny-payload-limit");
    }
    for(const auto& pose:batch.view.matrices)
        if(!charge(1,sizeof(pose)) || !charge(pose.skin.joints.size(),sizeof(std::array<float,12>)))
            return fail("probe-fullbright-shiny-payload-limit");
    return S_OK;
}

// Reuses the canonical shader without a source exposure/atmosphere variant.
// The typed native bank is already recorded on this exact producer list. It
// retains prior/fresh feedback leases and never uploads rendered GL probe images.
class ProbeFullbrightShinySceneFrame
{
    template<class T>using Com=Microsoft::WRL::ComPtr<T>;
    ProbeFullbrightShinySceneBatch mBatch;
    std::unique_ptr<FullbrightShinySceneRecorder> mOwner;
    std::shared_ptr<const NativeSpatialProbeBinding> mBinding;
    Com<IUnknown> mDevice;
    Com<ID3D12GraphicsCommandList> mList;
    Com<ID3D12Resource> mColor,mDepth;
    Frame mFrame;Extent mExtent;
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
    ProbeFullbrightShinySceneFrame()=default;
    ProbeFullbrightShinySceneFrame(const ProbeFullbrightShinySceneFrame&)=delete;
    ProbeFullbrightShinySceneFrame& operator=(const ProbeFullbrightShinySceneFrame&)=delete;
    HRESULT create(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const ProbeFullbrightShinySceneBatch& batch,Frame frame,Extent extent,
        const TerrainPbrLightingSnapshot& pbr,std::shared_ptr<const NativeSpatialProbeBinding> binding,
        std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();
        if(mCreateAttempted)return fail(E_UNEXPECTED,"probe-fullbright-shiny-create-already-attempted",diagnostics);
        mCreateAttempted=true;
        HRESULT hr=validateProbeFullbrightShinySceneBatch(batch,frame,extent,diagnostics);if(FAILED(hr))return hr;
        if(!device || !binding || !binding->validFor(device,list,frame.number))
            return fail(E_INVALIDARG,"probe-fullbright-shiny-native-bank-scope",diagnostics);
        const auto metadata=binding->defaultInputs().metadata();
        const auto& volume=binding->snapshot();const auto& global=volume.volume().influences()[0];
        if(!pbr.validFor(frame.number,&metadata,true) || !pbr.probesEnabled || pbr.class2CpuSky ||
            (batch.geometry.ready() && batch.environmentTransform!=pbr.environmentTransform) ||
            pbr.environmentTransform!=volume.environmentTransform() || pbr.maxProbeLod!=binding->maxProbeLod() ||
            pbr.radianceScale!=global.parameters[1] || pbr.irradianceScale!=global.parameters[0] ||
            pbr.defaultProbeRadius!=global.sphere[3] ||
            !std::equal(pbr.defaultProbeCenterEye.begin(),pbr.defaultProbeCenterEye.end(),global.sphere.begin()))
            return fail(E_INVALIDARG,"probe-fullbright-shiny-native-bank-metadata",diagnostics);
        try
        {
            hr=device->QueryInterface(IID_PPV_ARGS(&mDevice));if(FAILED(hr))return hr;
            mBatch=batch;mFrame=frame;mExtent=extent;mBinding=std::move(binding);mList=list;
            if(batch.geometry.ready())
            {
                mOwner=std::make_unique<FullbrightShinySceneRecorder>();
                hr=mOwner->create(device,mBatch.geometry,mBatch.view,diagnostics,&pbr,nullptr,nullptr,mBinding,list);
                if(FAILED(hr))return hr;
            }
            mCreated=true;return S_OK;
        }
        catch(const std::bad_alloc&){return fail(E_OUTOFMEMORY,"probe-fullbright-shiny-allocation",diagnostics);}
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();
        if(!mCreated || mRecordAttempted)return fail(E_UNEXPECTED,"probe-fullbright-shiny-record-state",diagnostics);
        mRecordAttempted=true;
        Com<ID3D12Device> device;
        if(!list || list!=mList.Get() || FAILED(list->GetDevice(IID_PPV_ARGS(&device))) ||
            !mBinding->validFor(device.Get(),list,mFrame.number) || !color || !depth || color==depth ||
            !sameDevice(color) || !sameDevice(depth) || mBinding->aliases(color) || mBinding->aliases(depth))
            return fail(E_INVALIDARG,"probe-fullbright-shiny-target-scope",diagnostics);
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
            return fail(E_INVALIDARG,"probe-fullbright-shiny-target-contract",diagnostics);
        if(mOwner)
        {
            const HRESULT hr=mOwner->validateRecordTargets(list,color,depth,mExtent.width,mExtent.height);
            if(FAILED(hr))return fail(hr,"probe-fullbright-shiny-target-alias-or-device",diagnostics);
        }
        mColor=color;mDepth=depth;
        if(!mOwner){mRecorded=true;return S_OK;}
        transition(list,color,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(list,depth,depthReadState,D3D12_RESOURCE_STATE_DEPTH_WRITE);
        const HRESULT hr=mOwner->record(list,color,depth,mExtent.width,mExtent.height);
        transition(list,depth,D3D12_RESOURCE_STATE_DEPTH_WRITE,depthReadState);
        transition(list,color,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(FAILED(hr))return fail(hr,"probe-fullbright-shiny-caller-list-record",diagnostics);
        mRecorded=true;return S_OK;
    }
    bool ready() const {return mCreated;}
    bool recorded() const {return mRecorded;}
    std::size_t drawCount() const {return mCreated?mBatch.geometry.geometry().draws().size():0;}
    unsigned defaultProbeUploadCount() const {return mCreated&&mOwner?mOwner->defaultProbeUploadCount():0;}
    const ProbeFullbrightShinySceneBatch& batch() const {return mBatch;}
    const Frame& frame() const {return mFrame;}
    Extent extent() const {return mExtent;}
};
}
