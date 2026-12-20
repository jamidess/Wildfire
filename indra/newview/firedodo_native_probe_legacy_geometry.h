// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Original non-blended legacy materials in a shared native source G-buffer.
#pragma once

#include "firedodo_native_legacy_material_pipeline.h"
#include "firedodo_native_legacy_material_resources.h"

#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace firedodo_native
{
struct ProbeLegacyGeometryBatch
{
    bool observed=false;
    LegacyMaterialSnapshot geometry;
    GrassFrameView view;
};

inline bool probeLegacyGeometryInputEmpty(const LegacyMaterialSnapshot& geometry,const GrassFrameView& view)
{
    const auto& id=geometry.identity();
    return !id.frame && !id.epoch && !id.resource && !id.revision &&
        geometry.vertices().empty() && geometry.indices().empty() && geometry.draws().empty() &&
        geometry.textures().empty() && geometry.samplerTextureIndices().empty() &&
        !view.width && !view.height && view.matrices.empty() && view.clear==std::array<float,4>{};
}

// An observed empty material pool is valid only as a contribution to a scene
// whose owner additionally proves at least one actual draw in some family.
inline HRESULT validateProbeLegacyGeometryBatch(const ProbeLegacyGeometryBatch& batch,
    Frame frame,Extent extent,std::string* diagnostics=nullptr)
{
    const auto fail=[&](const char* reason) {
        if(diagnostics)*diagnostics=reason;return E_INVALIDARG;
    };
    if(!frame.valid() || frame.number==invalidCompletion || !extent.valid() || !batch.observed)
        return fail("probe-legacy-geometry-frame-extent-observation");
    const auto& source=batch.geometry;const auto& view=batch.view;
    if(probeLegacyGeometryInputEmpty(source,view))return S_OK;
    if(!source.ready() || source.identity().frame!=frame.number ||
        !view.valid(source.draws().size()) || view.width!=extent.width || view.height!=extent.height)
        return fail("probe-legacy-geometry-source-frame-view");
    if(!probeLegacySourceOrder(source.draws()))return fail("probe-legacy-geometry-source-pass-order");
    for(const auto texture:source.samplerTextureIndices())
        if(texture>=source.textures().size())return fail("probe-legacy-geometry-sampler-texture-range");
    for(std::size_t index=0;index<source.draws().size();++index)
    {
        const auto& draw=source.draws()[index];const auto& palette=view.matrices[index].skin.joints;
        if(draw.skinned!=!palette.empty())return fail("probe-legacy-geometry-skin-palette");
        if(!draw.vertexCount || !draw.indexCount || draw.indexCount%3 ||
            draw.firstVertex>source.vertices().size() ||
            draw.vertexCount>source.vertices().size()-draw.firstVertex ||
            draw.firstIndex>source.indices().size() ||
            draw.indexCount>source.indices().size()-draw.firstIndex)
            return fail("probe-legacy-geometry-draw-range");
        for(std::size_t at=draw.firstIndex;at<static_cast<std::size_t>(draw.firstIndex)+draw.indexCount;++at)
            if(source.indices()[at]<draw.firstVertex ||
                source.indices()[at]-draw.firstVertex>=draw.vertexCount)
                return fail("probe-legacy-geometry-index-range");
        for(unsigned role=0;role<3;++role)
            if(draw.textureIndices[role]>=source.textures().size() ||
                draw.samplerIndices[role]>=source.samplerTextureIndices().size())
                return fail("probe-legacy-geometry-texture-sampler-range");
        if(draw.skinned)for(std::size_t vertex=draw.firstVertex;
            vertex<static_cast<std::size_t>(draw.firstVertex)+draw.vertexCount;++vertex)
            if(!validSkinWeights(source.vertices()[vertex].weights,palette.size()))
                return fail("probe-legacy-geometry-skin-weights");
    }
    return S_OK;
}

// Creation prepares every material asset and pose upload without recording
// commands. The containing scene retains the snapshot and these resources
// through the producer's authoritative retirement fence.
class ProbeLegacyGeometryResources
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    LegacyMaterialGraphicsPipeline mPipeline;
    LegacyMaterialResourceSet mResources;
    Com<ID3D12Resource> mConstants,mSkinPalette;
    std::vector<UINT64> mSkinOffsets;
    static HRESULT upload(ID3D12Device* device,const void* data,UINT64 bytes,Com<ID3D12Resource>& output)
    {
        if(!data || !bytes)return E_INVALIDARG;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=bytes;desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output));
        if(FAILED(hr))return hr;
        void* mapped=nullptr;const D3D12_RANGE empty{0,0};
        hr=output->Map(0,&empty,&mapped);if(FAILED(hr))return hr;
        std::memcpy(mapped,data,static_cast<std::size_t>(bytes));
        const D3D12_RANGE written{0,static_cast<SIZE_T>(bytes)};
        output->Unmap(0,&written);return S_OK;
    }
public:
    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,
        const ProbeLegacyGeometryBatch& batch,std::string* diagnostics)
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
        std::vector<std::array<float,12>> joints{{{1,0,0,0, 0,1,0,0, 0,0,1,0}}};
        mSkinOffsets.resize(source.draws().size(),0);
        for(std::size_t index=0;index<source.draws().size();++index)
        {
            const auto& palette=view.matrices[index].skin.joints;if(palette.empty())continue;
            mSkinOffsets[index]=joints.size()*sizeof(joints[0]);
            joints.insert(joints.end(),palette.begin(),palette.end());
        }
        return upload(device,joints.data(),joints.size()*sizeof(joints[0]),mSkinPalette);
    }
    bool record(ID3D12GraphicsCommandList* list)
    {
        if(mSkinOffsets.empty())return true;
        if(!mResources.recordUploads(list))return false;
        list->SetPipelineState(mPipeline.pipeline());list->SetGraphicsRootSignature(mPipeline.root());
        ID3D12DescriptorHeap* heaps[]{mResources.srvHeap(),mResources.samplerHeap()};
        list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootDescriptorTable(LegacyMaterialGraphicsPipeline::samplerRoot,mResources.sampler());
        for(std::size_t index=0;index<mResources.draws().size();++index)
        {
            const auto& draw=mResources.draws()[index];
            list->SetGraphicsRootConstantBufferView(LegacyMaterialGraphicsPipeline::constantRoot,
                mConstants->GetGPUVirtualAddress()+index*LegacyMaterialDrawConstants::stride);
            list->SetGraphicsRootDescriptorTable(LegacyMaterialGraphicsPipeline::textureRoot,
                mResources.srv(static_cast<unsigned>(index)));
            list->SetGraphicsRootShaderResourceView(LegacyMaterialGraphicsPipeline::skinRoot,
                mSkinPalette->GetGPUVirtualAddress()+mSkinOffsets[index]);
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        return true;
    }
};
}
