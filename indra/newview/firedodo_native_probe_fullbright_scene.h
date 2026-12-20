// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Ordinary fullbright base/mask after native probe material source lighting.
#pragma once
#include "firedodo_native_probe_source_limits.h"

#include "firedodo_native_fullbright_scene.h"

#include <array>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace firedodo_native
{
struct ProbeFullbrightSceneBatch
{
    bool alphaMask=false,observed=false;
    FullbrightSnapshot geometry;
    GrassFrameView view;
};

inline bool probeFullbrightSceneInputEmpty(const FullbrightSnapshot& geometry,const GrassFrameView& view)
{
    const auto& id=geometry.identity();
    return !id.frame && !id.epoch && !id.resource && !id.revision &&
        geometry.vertices().empty() && geometry.indices().empty() && geometry.draws().empty() &&
        geometry.states().empty() && geometry.textures().empty() && geometry.samplerTextureIndices().empty() &&
        geometry.captureOrder()==FullbrightCaptureOrder::BaseStaticThenRigged &&
        !view.width && !view.height && view.matrices.empty() && view.clear==std::array<float,4>{};
}

// Explicitly empty base/mask pools are valid here; the containing bounded
// source separately proves at least one material or fullbright draw overall.
inline HRESULT validateProbeFullbrightSceneBatches(const std::vector<ProbeFullbrightSceneBatch>& batches,
    Frame frame,Extent extent,std::string* diagnostics=nullptr)
{
    if(diagnostics)diagnostics->clear();
    const auto fail=[&](const char* reason) {
        if(diagnostics)*diagnostics=reason;return E_INVALIDARG;
    };
    if(!frame.valid() || frame.number==invalidCompletion || !extent.valid() || batches.size()!=2 ||
        batches[0].alphaMask || !batches[1].alphaMask)
        return fail("probe-fullbright-frame-extent-order");
    const GrassFrameView* firstView=nullptr;
    std::size_t payload=0;
    SharedMipChargeTracker mipTracker;
    constexpr std::size_t maxPayload=ProbeSourcePayloadLimits::maxFaceBytes;
    const auto charge=[&](std::size_t count,std::size_t stride=1) {
        if(!stride || payload>maxPayload || count>(maxPayload-payload)/stride)return false;payload+=count*stride;return true;
    };
    for(const auto& batch:batches)
    {
        if(!batch.observed)return fail("probe-fullbright-unobserved-family");
        const auto& source=batch.geometry;const auto& view=batch.view;
        if(probeFullbrightSceneInputEmpty(source,view))continue;
        if(!source.ready() || source.identity().frame!=frame.number ||
            !view.valid(source.draws().size()) || view.width!=extent.width || view.height!=extent.height ||
            !probeFullbrightSourceOrder(source,batch.alphaMask))
            return fail("probe-fullbright-source-frame-view-order");
        if(firstView && firstView->clear!=view.clear)return fail("probe-fullbright-family-clear");
        if(!firstView)firstView=&view;
        if(!charge(source.vertices().size(),sizeof(FullbrightVertex)) ||
            !charge(source.indices().size(),sizeof(std::uint32_t)) ||
            !charge(source.draws().size(),sizeof(FullbrightDraw)) ||
            !charge(source.states().size(),sizeof(FullbrightDrawState)) ||
            !charge(source.samplerTextureIndices().size(),sizeof(std::uint32_t)))
            return fail("probe-fullbright-payload-limit");
        for(const auto& texture:source.textures())
        {
            if(texture.role!=SkyTextureRole::Environment || texture.validate()!=SkyTextureCheck::Ready)
                return fail("probe-fullbright-original-texture");
            for(const auto& mip:texture.mips)
                if(!mipTracker.charge(mip.bytes,charge))return fail("probe-fullbright-payload-limit");
        }
        for(const auto texture:source.samplerTextureIndices())
            if(texture>=source.textures().size())return fail("probe-fullbright-sampler-texture-range");
        for(std::size_t index=0;index<source.draws().size();++index)
        {
            const auto& draw=source.draws()[index];const auto& pose=view.matrices[index];
            if(!charge(1,sizeof(pose)) || !charge(pose.skin.joints.size(),sizeof(std::array<float,12>)))
                return fail("probe-fullbright-payload-limit");
            if(!probeFullbrightSourceState(source.states()[index],batch.alphaMask))
                return fail("probe-fullbright-source-state");
            if(draw.skinned!=!pose.skin.joints.empty())return fail("probe-fullbright-skin-palette");
            if(!draw.vertexCount || !draw.indexCount || draw.indexCount%3 ||
                draw.firstVertex>source.vertices().size() ||
                draw.vertexCount>source.vertices().size()-draw.firstVertex ||
                draw.firstIndex>source.indices().size() ||
                draw.indexCount>source.indices().size()-draw.firstIndex ||
                draw.textureIndex>=source.textures().size() || draw.samplerIndex>=source.samplerTextureIndices().size())
                return fail("probe-fullbright-draw-range");
            for(std::size_t at=draw.firstIndex;at<static_cast<std::size_t>(draw.firstIndex)+draw.indexCount;++at)
                if(source.indices()[at]<draw.firstVertex || source.indices()[at]-draw.firstVertex>=draw.vertexCount)
                    return fail("probe-fullbright-index-range");
            if(draw.skinned)for(std::size_t at=draw.firstVertex;
                at<static_cast<std::size_t>(draw.firstVertex)+draw.vertexCount;++at)
                if(!validSkinWeights(source.vertices()[at].weights,pose.skin.joints.size()))
                    return fail("probe-fullbright-skin-weights");
        }
    }
    return S_OK;
}

// This owner reuses the canonical ordinary fullbright shader and draw-state
// implementation unchanged. It adds only source admission, deep ownership,
// caller-list target validation and explicit source boundary transitions.
// The authoritative producer retains it through retirement, even on failure.
class ProbeFullbrightSceneFrame
{
    template<class T>using Com=Microsoft::WRL::ComPtr<T>;
    std::vector<ProbeFullbrightSceneBatch> mBatches;
    std::array<std::unique_ptr<FullbrightSceneRecorder>,2> mOwners;
    Com<IUnknown> mDevice;
    Com<ID3D12GraphicsCommandList> mList;
    Com<ID3D12Resource> mColor,mDepth;
    Frame mFrame;Extent mExtent;
    std::size_t mDraws=0;
    bool mCreateAttempted=false,mCreated=false,mRecordAttempted=false,mRecorded=false;
    bool mFamilyMode=false;
    std::array<bool,2> mFamilyAttempted{},mFamilyRecorded{};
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
    ProbeFullbrightSceneFrame()=default;
    ProbeFullbrightSceneFrame(const ProbeFullbrightSceneFrame&)=delete;
    ProbeFullbrightSceneFrame& operator=(const ProbeFullbrightSceneFrame&)=delete;
    HRESULT create(ID3D12Device* device,const std::vector<ProbeFullbrightSceneBatch>& batches,
        Frame frame,Extent extent,std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();
        if(mCreateAttempted)return fail(E_UNEXPECTED,"probe-fullbright-create-already-attempted",diagnostics);
        mCreateAttempted=true;
        if(!device)return fail(E_INVALIDARG,"probe-fullbright-device",diagnostics);
        HRESULT hr=validateProbeFullbrightSceneBatches(batches,frame,extent,diagnostics);if(FAILED(hr))return hr;
        try
        {
            hr=device->QueryInterface(IID_PPV_ARGS(&mDevice));if(FAILED(hr))return hr;
            mBatches=batches;mFrame=frame;mExtent=extent;
            for(std::size_t index=0;index<mBatches.size();++index)
            {
                const auto& batch=mBatches[index];if(!batch.geometry.ready())continue;
                mOwners[index]=std::make_unique<FullbrightSceneRecorder>();
                hr=mOwners[index]->create(device,batch.geometry,batch.view,diagnostics);if(FAILED(hr))return hr;
                mDraws+=batch.geometry.draws().size();
            }
            mCreated=true;return S_OK;
        }
        catch(const std::bad_alloc&){return fail(E_OUTOFMEMORY,"probe-fullbright-allocation",diagnostics);}
    }
    // The material lighting boundary is COPY_SOURCE. Its deferred scene depth
    // remains in both shader-read states. Preserve those exact contracts and
    // never clear either shared target between base and mask source families.
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();
        if(!mCreated || mRecordAttempted || mFamilyMode)return fail(E_UNEXPECTED,"probe-fullbright-record-state",diagnostics);
        mRecordAttempted=true;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !color || !depth || color==depth ||
            !sameDevice(list) || !sameDevice(color) || !sameDevice(depth))
            return fail(E_INVALIDARG,"probe-fullbright-target-scope",diagnostics);
        const auto extentMatches=[&](const D3D12_RESOURCE_DESC& desc) {
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Width==mExtent.width &&
                desc.Height==mExtent.height && desc.DepthOrArraySize==1 && desc.MipLevels==1 &&
                desc.SampleDesc.Count==1 && !desc.SampleDesc.Quality && !(desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
        };
        const auto colorDesc=color->GetDesc(),depthDesc=depth->GetDesc();
        if(!extentMatches(colorDesc) || !extentMatches(depthDesc) ||
            colorDesc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
            !(colorDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
            (depthDesc.Format!=DXGI_FORMAT_D32_FLOAT && depthDesc.Format!=DXGI_FORMAT_R32_TYPELESS) ||
            !(depthDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL))
            return fail(E_INVALIDARG,"probe-fullbright-target-contract",diagnostics);
        for(const auto& owner:mOwners)if(owner)
        {
            const HRESULT hr=owner->validateRecordTargets(list,color,depth,mExtent.width,mExtent.height);
            if(FAILED(hr))return fail(hr,"probe-fullbright-target-alias-or-device",diagnostics);
        }
        mList=list;mColor=color;mDepth=depth;
        if(!mDraws){mRecorded=true;return S_OK;}
        transition(list,color,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(list,depth,depthReadState,D3D12_RESOURCE_STATE_DEPTH_WRITE);
        HRESULT hr=S_OK;
        for(auto& owner:mOwners)if(owner)
        {
            hr=owner->record(list,color,depth,mExtent.width,mExtent.height);
            if(FAILED(hr))break;
        }
        transition(list,depth,D3D12_RESOURCE_STATE_DEPTH_WRITE,depthReadState);
        transition(list,color,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(FAILED(hr))return fail(hr,"probe-fullbright-caller-list-record",diagnostics);
        mRecorded=true;return S_OK;
    }
    // The bounded shiny source interposes its BUMP contribution between the
    // ordinary base and mask pools. Each family remains one-use, and both
    // target generations and their boundary states stay identical throughout.
    HRESULT recordFamily(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        unsigned family,std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();
        if(!mCreated || mRecordAttempted || family>=mOwners.size() || mFamilyAttempted[family] ||
            (family==1 && !mFamilyRecorded[0]))
            return fail(E_UNEXPECTED,"probe-fullbright-family-record-state",diagnostics);
        mFamilyMode=true;mFamilyAttempted[family]=true;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !color || !depth || color==depth ||
            !sameDevice(list) || !sameDevice(color) || !sameDevice(depth) ||
            (mList && (list!=mList.Get() || color!=mColor.Get() || depth!=mDepth.Get())))
            return fail(E_INVALIDARG,"probe-fullbright-family-target-scope",diagnostics);
        const auto extentMatches=[&](const D3D12_RESOURCE_DESC& desc) {
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Width==mExtent.width &&
                desc.Height==mExtent.height && desc.DepthOrArraySize==1 && desc.MipLevels==1 &&
                desc.SampleDesc.Count==1 && !desc.SampleDesc.Quality && !(desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
        };
        const auto colorDesc=color->GetDesc(),depthDesc=depth->GetDesc();
        if(!extentMatches(colorDesc) || !extentMatches(depthDesc) ||
            colorDesc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
            !(colorDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
            (depthDesc.Format!=DXGI_FORMAT_D32_FLOAT && depthDesc.Format!=DXGI_FORMAT_R32_TYPELESS) ||
            !(depthDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL))
            return fail(E_INVALIDARG,"probe-fullbright-family-target-contract",diagnostics);
        for(const auto& owner:mOwners)if(owner)
        {
            const HRESULT hr=owner->validateRecordTargets(list,color,depth,mExtent.width,mExtent.height);
            if(FAILED(hr))return fail(hr,"probe-fullbright-family-target-alias-or-device",diagnostics);
        }
        mList=list;mColor=color;mDepth=depth;
        if(mOwners[family])
        {
            transition(list,color,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(list,depth,depthReadState,D3D12_RESOURCE_STATE_DEPTH_WRITE);
            const HRESULT hr=mOwners[family]->record(list,color,depth,mExtent.width,mExtent.height);
            transition(list,depth,D3D12_RESOURCE_STATE_DEPTH_WRITE,depthReadState);
            transition(list,color,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            if(FAILED(hr))return fail(hr,"probe-fullbright-family-caller-list-record",diagnostics);
        }
        mFamilyRecorded[family]=true;mRecorded=mFamilyRecorded[0] && mFamilyRecorded[1];return S_OK;
    }
    bool ready() const {return mCreated;}
    bool recorded() const {return mRecorded;}
    std::size_t drawCount() const {return mCreated?mDraws:0;}
    const std::vector<ProbeFullbrightSceneBatch>& batches() const {return mBatches;}
    const Frame& frame() const {return mFrame;}
    Extent extent() const {return mExtent;}
};
}
