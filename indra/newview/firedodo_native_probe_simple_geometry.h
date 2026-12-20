// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Original Simple opaque/mask geometry admitted to a shared native source G-buffer.
#pragma once

#include "firedodo_native_grass_pipeline.h"
#include "firedodo_native_grass_resources.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace firedodo_native
{
struct ProbeSimpleGeometryBatch
{
    TexturedMeshMode mode=TexturedMeshMode::OpaqueSimple;
    bool observed=false;
    GrassSnapshot geometry;
    GrassFrameView view;
};

inline bool probeSimpleGeometryInputEmpty(const GrassSnapshot& geometry,const GrassFrameView& view)
{
    const auto& id=geometry.identity();
    return !id.frame && !id.epoch && !id.resource && !id.revision &&
        geometry.vertices().empty() && geometry.indices().empty() && geometry.draws().empty() &&
        geometry.textures().empty() && !view.width && !view.height && view.matrices.empty() &&
        view.clear==std::array<float,4>{};
}

// This validator deliberately admits two explicit empty families. The owning
// mixed scene must additionally prove at least one actual PBR or Simple draw.
inline HRESULT validateProbeSimpleGeometryBatches(const std::vector<ProbeSimpleGeometryBatch>& batches,
    Frame frame,Extent extent,std::string* diagnostics=nullptr)
{
    const auto fail=[&](const char* reason) {
        if(diagnostics)*diagnostics=reason;return E_INVALIDARG;
    };
    if(!frame.valid() || frame.number==invalidCompletion || !extent.valid() || batches.size()!=2)
        return fail("probe-simple-geometry-frame-extent-count");
    if(batches[0].mode!=TexturedMeshMode::OpaqueSimple || batches[1].mode!=TexturedMeshMode::AlphaMask)
        return fail("probe-simple-geometry-batch-order");
    const GrassFrameView* firstView=nullptr;
    for(const auto& batch:batches)
    {
        if(!batch.observed)return fail("probe-simple-geometry-unobserved");
        const auto& source=batch.geometry;const auto& view=batch.view;
        if(probeSimpleGeometryInputEmpty(source,view))continue;
        if(!source.ready() || source.identity().frame!=frame.number ||
            !view.valid(source.draws().size()) || view.width!=extent.width || view.height!=extent.height)
            return fail("probe-simple-geometry-source-frame-view");
        if(firstView && firstView->clear!=view.clear)return fail("probe-simple-geometry-batch-clear");
        if(!firstView)firstView=&view;
        for(std::size_t index=0;index<source.draws().size();++index)
        {
            const auto& draw=source.draws()[index];const auto& palette=view.matrices[index].skin.joints;
            if(draw.skinned!=!palette.empty())return fail("probe-simple-geometry-skin-palette");
            if(draw.firstVertex>source.vertices().size() ||
                draw.vertexCount>source.vertices().size()-draw.firstVertex ||
                draw.firstIndex>source.indices().size() ||
                draw.indexCount>source.indices().size()-draw.firstIndex ||
                draw.textureIndex>=source.textures().size())
                return fail("probe-simple-geometry-draw-range");
            if(draw.skinned)for(std::size_t vertex=draw.firstVertex;
                vertex<static_cast<std::size_t>(draw.firstVertex)+draw.vertexCount;++vertex)
                if(!validSkinWeights(source.vertices()[vertex].weights,palette.size()))
                    return fail("probe-simple-geometry-skin-weights");
        }
    }
    return S_OK;
}

// Per-family resources. Creation records no commands. The mixed owner keeps
// the source snapshots and this complete resource bundle through retirement.
class ProbeSimpleGeometryResources
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    GrassGraphicsPipeline mPipeline;
    GrassResourceSet mResources;
    Com<ID3D12Resource> mSkinPalette;
    std::vector<UINT64> mSkinOffsets;
    std::vector<std::array<float,GrassGraphicsPipeline::constantWords>> mConstants;
public:
    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,
        const ProbeSimpleGeometryBatch& batch,std::string* diagnostics)
    {
        const auto& source=batch.geometry;const auto& view=batch.view;
        if(!source.ready())return S_OK;
        // Shared targets use their captured canonical source-eye projection.
        // Unlike the standalone mask diagnostic, no private mirrored target
        // or row-normalization pass is interposed between material families.
        HRESULT hr=mPipeline.create(device,config,diagnostics,batch.mode,false);
        if(FAILED(hr))return hr;
        hr=mResources.create(device,source);if(FAILED(hr))return hr;
        std::vector<std::array<float,12>> joints{{{1,0,0,0, 0,1,0,0, 0,0,1,0}}};
        mSkinOffsets.resize(source.draws().size(),0);mConstants.resize(source.draws().size());
        for(std::size_t index=0;index<source.draws().size();++index)
        {
            const auto& draw=source.draws()[index];const auto& matrices=view.matrices[index];
            auto& constants=mConstants[index];constants.fill(0);
            std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),constants.begin());
            std::copy(matrices.modelView.begin(),matrices.modelView.end(),constants.begin()+16);
            std::copy(matrices.normalTransform.begin(),matrices.normalTransform.end(),constants.begin()+32);
            std::copy_n(draw.textureMatrix.begin(),4,constants.begin()+44);
            std::copy_n(draw.textureMatrix.begin()+4,4,constants.begin()+48);
            constants[52]=draw.alphaCutoff;constants[53]=matrices.skin.joints.empty()?0.f:1.f;
            constants[54]=static_cast<float>(matrices.skin.joints.size());
            if(matrices.skin.joints.empty())continue;
            mSkinOffsets[index]=joints.size()*sizeof(joints[0]);
            joints.insert(joints.end(),matrices.skin.joints.begin(),matrices.skin.joints.end());
        }
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=joints.size()*sizeof(joints[0]);desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&mSkinPalette));
        if(FAILED(hr))return hr;
        void* mapped=nullptr;const D3D12_RANGE empty{0,0};
        hr=mSkinPalette->Map(0,&empty,&mapped);if(FAILED(hr))return hr;
        std::memcpy(mapped,joints.data(),static_cast<std::size_t>(desc.Width));
        const D3D12_RANGE written{0,static_cast<SIZE_T>(desc.Width)};
        mSkinPalette->Unmap(0,&written);return S_OK;
    }
    bool record(ID3D12GraphicsCommandList* list)
    {
        if(mConstants.empty())return true;
        if(!mResources.recordUploads(list))return false;
        list->SetPipelineState(mPipeline.pipeline());list->SetGraphicsRootSignature(mPipeline.root());
        ID3D12DescriptorHeap* heaps[]{mResources.srvHeap(),mResources.samplerHeap()};
        list->SetDescriptorHeaps(2,heaps);
        for(std::size_t index=0;index<mResources.draws().size();++index)
        {
            const auto& draw=mResources.draws()[index];
            list->SetGraphicsRoot32BitConstants(GrassGraphicsPipeline::constantRoot,
                GrassGraphicsPipeline::constantWords,mConstants[index].data(),0);
            list->SetGraphicsRootShaderResourceView(GrassGraphicsPipeline::skinRoot,
                mSkinPalette->GetGPUVirtualAddress()+mSkinOffsets[index]);
            list->SetGraphicsRootDescriptorTable(GrassGraphicsPipeline::textureRoot,mResources.srv(draw.textureIndex));
            list->SetGraphicsRootDescriptorTable(GrassGraphicsPipeline::samplerRoot,mResources.sampler(draw.textureIndex));
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        return true;
    }
};
}
