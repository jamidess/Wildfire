// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Deferred BUMP geometry in the native source's shared material G-buffer.
#pragma once
#include "firedodo_native_probe_source_limits.h"

#include "firedodo_native_probe_bump.h"
#include "firedodo_native_bump_pipeline.h"
#include "firedodo_native_legacy_material_resources.h"

namespace firedodo_native
{
struct ProbeBumpGeometryBatch
{
    bool observed=false;
    LegacyMaterialSnapshot geometry;
    GrassFrameView view;
};

inline HRESULT validateProbeBumpGeometryBatch(const ProbeBumpGeometryBatch& batch,
    Frame frame,Extent extent,std::string* diagnostics=nullptr)
{
    if(diagnostics)diagnostics->clear();
    const auto fail=[&](const char* reason){if(diagnostics)*diagnostics=reason;return E_INVALIDARG;};
    if(!frame.valid() || frame.number==invalidCompletion || !extent.valid() || !batch.observed)
        return fail("probe-bump-frame-extent-observation");
    if(probeBumpSourceInputEmpty(batch.geometry,batch.view))return S_OK;
    if(!probeBumpSourceGeometryValid(batch.geometry,batch.view,frame.number,extent) ||
        !validBumpSnapshot(batch.geometry))return fail("probe-bump-source-frame-view-order");
    std::size_t bytes=0;constexpr std::size_t limit=ProbeSourcePayloadLimits::maxFaceBytes;
    SharedMipChargeTracker mipTracker;
    const auto charge=[&](std::size_t count,std::size_t stride=1) {
        if(!stride || bytes>limit || count>(limit-bytes)/stride)return false;bytes+=count*stride;return true;
    };
    if(!charge(batch.geometry.vertices().size(),sizeof(LegacyMaterialVertex)) ||
        !charge(batch.geometry.indices().size(),sizeof(std::uint32_t)) ||
        !charge(batch.geometry.draws().size(),sizeof(LegacyMaterialDraw)) ||
        !charge(batch.geometry.samplerTextureIndices().size(),sizeof(std::uint32_t)))
        return fail("probe-bump-payload-limit");
    for(const auto& texture:batch.geometry.textures())
    {
        if(texture.role!=SkyTextureRole::Environment || texture.validate()!=SkyTextureCheck::Ready)
            return fail("probe-bump-original-texture");
        for(const auto& mip:texture.mips)if(!mipTracker.charge(mip.bytes,charge))return fail("probe-bump-payload-limit");
    }
    for(const auto& pose:batch.view.matrices)
        if(!charge(1,sizeof(pose)) || !charge(pose.skin.joints.size(),sizeof(std::array<float,12>)))
            return fail("probe-bump-payload-limit");
    return S_OK;
}

// Creation prepares every resource before the shared G-buffer is cleared.
// The containing geometry frame retains these assets through its submit fence.
class ProbeBumpGeometryResources
{
    template<class T>using Com=Microsoft::WRL::ComPtr<T>;
    BumpGraphicsPipeline mPipeline;
    LegacyMaterialResourceSet mResources;
    Com<ID3D12Resource> mConstants,mSkin;
    std::vector<UINT64> mSkinOffsets;
    static HRESULT upload(ID3D12Device* device,const void* data,UINT64 bytes,Com<ID3D12Resource>& output)
    {
        if(!data || !bytes)return E_INVALIDARG;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=bytes;desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output));if(FAILED(hr))return hr;
        void* mapped=nullptr;const D3D12_RANGE empty{0,0};
        hr=output->Map(0,&empty,&mapped);if(FAILED(hr))return hr;
        std::memcpy(mapped,data,static_cast<std::size_t>(bytes));
        const D3D12_RANGE written{0,static_cast<SIZE_T>(bytes)};output->Unmap(0,&written);return S_OK;
    }
public:
    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,
        const ProbeBumpGeometryBatch& batch,std::string* diagnostics)
    {
        const auto& source=batch.geometry;const auto& view=batch.view;
        if(!source.ready())return S_OK;
        HRESULT hr=mPipeline.create(device,config,diagnostics);if(FAILED(hr))return hr;
        hr=mResources.create(device,source);if(FAILED(hr))return hr;
        std::vector<std::uint8_t> constants(source.draws().size()*LegacyMaterialDrawConstants::stride,0);
        for(std::size_t index=0;index<source.draws().size();++index)
        {
            const LegacyMaterialDrawConstants data(view.matrices[index],source.draws()[index]);
            std::memcpy(constants.data()+index*LegacyMaterialDrawConstants::stride,data.data.data(),sizeof(data.data));
        }
        hr=upload(device,constants.data(),constants.size(),mConstants);if(FAILED(hr))return hr;
        std::vector<std::array<float,12>> joints{{{1,0,0,0,0,1,0,0,0,0,1,0}}};
        mSkinOffsets.resize(source.draws().size(),0);
        for(std::size_t index=0;index<source.draws().size();++index)
        {
            const auto& palette=view.matrices[index].skin.joints;if(palette.empty())continue;
            mSkinOffsets[index]=joints.size()*sizeof(joints[0]);
            joints.insert(joints.end(),palette.begin(),palette.end());
        }
        return upload(device,joints.data(),joints.size()*sizeof(joints[0]),mSkin);
    }
    bool record(ID3D12GraphicsCommandList* list)
    {
        if(mSkinOffsets.empty())return true;
        if(!mResources.recordUploads(list))return false;
        list->SetPipelineState(mPipeline.pipeline());list->SetGraphicsRootSignature(mPipeline.root());
        ID3D12DescriptorHeap* heaps[]{mResources.srvHeap(),mResources.samplerHeap()};list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootDescriptorTable(BumpGraphicsPipeline::samplerRoot,mResources.sampler());
        for(std::size_t index=0;index<mResources.draws().size();++index)
        {
            const auto& draw=mResources.draws()[index];
            list->SetGraphicsRootConstantBufferView(BumpGraphicsPipeline::constantRoot,
                mConstants->GetGPUVirtualAddress()+index*LegacyMaterialDrawConstants::stride);
            list->SetGraphicsRootDescriptorTable(BumpGraphicsPipeline::textureRoot,mResources.srv(static_cast<unsigned>(index)));
            list->SetGraphicsRootShaderResourceView(BumpGraphicsPipeline::skinRoot,
                mSkin->GetGPUVirtualAddress()+mSkinOffsets[index]);
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        return true;
    }
};
}
