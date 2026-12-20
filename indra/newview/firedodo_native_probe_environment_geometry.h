// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Original terrain and classic vegetation recorded into the caller's shared
// local-source G-buffer. This owns resources, never targets or a submission.
#pragma once

#include "firedodo_native_probe_environment.h"
#include "firedodo_native_probe_simple_geometry.h"
#include "firedodo_native_terrain_pipeline.h"
#include "firedodo_native_terrain_resources.h"
#include "firedodo_native_tree_pipeline.h"
#include "firedodo_native_tree_resources.h"
#include <memory>

namespace firedodo_native
{
class ProbeEnvironmentGeometryResources
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    struct Terrain
    {
        TerrainResourceSet resources;
        TerrainGraphicsPipeline legacy,pbr;
        Com<ID3D12Resource> pbrConstants;
        std::vector<std::array<float,TerrainGraphicsPipeline::constantWords>> constants;
        std::vector<bool> isPbr;
    };
    struct Tree
    {
        TreeResourceSet resources;
        TreeGraphicsPipeline pipeline;
        std::vector<std::array<float,TreeGraphicsPipeline::constantWords>> constants;
    };
    Com<ID3D12Device> mDevice;
    std::vector<std::unique_ptr<Terrain>> mTerrain;
    std::vector<std::unique_ptr<ProbeSimpleGeometryResources>> mGrass;
    std::vector<std::unique_ptr<Tree>> mTrees;
    bool mCreated=false;
public:
    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,
        const ProbeEnvironmentBatch& batch,std::string* diagnostics)
    {
        if(mCreated || !device || !config.valid() || !config.emissive ||
            config.layout!=CloudTargetLayout::ViewerHDR)return E_INVALIDARG;
        mDevice=device;
        for(const auto& item:batch.terrain)
        {
            auto owner=std::make_unique<Terrain>();const auto& source=item.snapshot;
            HRESULT hr=owner->legacy.create(device,config,diagnostics);if(FAILED(hr))return hr;
            if(source.hasPbrMaterials())
            {
                hr=owner->pbr.create(device,config,diagnostics,TerrainMode::PbrMaterials);if(FAILED(hr))return hr;
                D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
                D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
                desc.Width=source.draws().size()*PbrTerrainDrawConstants::stride;
                desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;
                desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                    D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&owner->pbrConstants));
                if(FAILED(hr))return hr;
                void* mapped=nullptr;const D3D12_RANGE empty{0,0};
                hr=owner->pbrConstants->Map(0,&empty,&mapped);if(FAILED(hr))return hr;
                std::memset(mapped,0,static_cast<std::size_t>(desc.Width));
                for(std::size_t index=0;index<source.draws().size();++index)
                {
                    const auto& material=source.materialAt(source.draws()[index].materialBatch);
                    if(material.mode!=TerrainMode::PbrMaterials)continue;
                    const PbrTerrainDrawConstants data(item.view.matrices[index],material);
                    std::memcpy(static_cast<std::uint8_t*>(mapped)+index*PbrTerrainDrawConstants::stride,
                        data.data.data(),sizeof(data.data));
                }
                const D3D12_RANGE written{0,static_cast<SIZE_T>(desc.Width)};
                owner->pbrConstants->Unmap(0,&written);
            }
            hr=owner->resources.create(device,source);if(FAILED(hr))return hr;
            owner->constants.resize(source.draws().size());owner->isPbr.resize(source.draws().size());
            for(std::size_t index=0;index<source.draws().size();++index)
            {
                const auto& matrices=item.view.matrices[index];
                const auto& material=source.materialAt(source.draws()[index].materialBatch);
                auto& constants=owner->constants[index];
                std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),constants.begin());
                std::copy(matrices.modelView.begin(),matrices.modelView.end(),constants.begin()+16);
                std::copy(matrices.normalTransform.begin(),matrices.normalTransform.end(),constants.begin()+32);
                std::copy(material.objectPlaneS.begin(),material.objectPlaneS.end(),constants.begin()+48);
                std::copy(material.objectPlaneT.begin(),material.objectPlaneT.end(),constants.begin()+52);
                owner->isPbr[index]=material.mode==TerrainMode::PbrMaterials;
            }
            mTerrain.push_back(std::move(owner));
        }
        for(const auto& item:batch.grass)
        {
            auto owner=std::make_unique<ProbeSimpleGeometryResources>();
            ProbeSimpleGeometryBatch grass;grass.mode=TexturedMeshMode::GrassMask;grass.observed=true;
            grass.geometry=item.geometry;grass.view=item.view;
            const HRESULT hr=owner->create(device,config,grass,diagnostics);if(FAILED(hr))return hr;
            mGrass.push_back(std::move(owner));
        }
        for(const auto& item:batch.trees)
        {
            auto owner=std::make_unique<Tree>();
            HRESULT hr=owner->pipeline.create(device,config,diagnostics);if(FAILED(hr))return hr;
            hr=owner->resources.create(device,item.geometry);if(FAILED(hr))return hr;
            owner->constants.resize(item.geometry.draws().size());
            for(std::size_t index=0;index<item.geometry.draws().size();++index)
            {
                const auto& matrices=item.view.matrices[index];auto& constants=owner->constants[index];
                std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),constants.begin());
                std::copy(matrices.modelView.begin(),matrices.modelView.end(),constants.begin()+16);
                std::copy(matrices.normalTransform.begin(),matrices.normalTransform.end(),constants.begin()+32);
                std::copy_n(item.geometry.material().textureMatrix.begin(),4,constants.begin()+44);
                std::copy_n(item.geometry.material().textureMatrix.begin()+4,4,constants.begin()+48);
                constants[52]=item.geometry.material().alphaCutoff;
            }
            mTrees.push_back(std::move(owner));
        }
        mCreated=true;return S_OK;
    }
    bool recordTerrain(ID3D12GraphicsCommandList* list)
    {
        if(!mCreated || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT)return false;
        for(const auto& owner:mTerrain)
        {
            if(!owner->resources.recordUploads(list))return false;
            ID3D12DescriptorHeap* heaps[]{owner->resources.srvHeap(),owner->resources.samplerHeap()};
            list->SetDescriptorHeaps(2,heaps);
            for(std::size_t index=0;index<owner->resources.draws().size();++index)
            {
                const auto& draw=owner->resources.draws()[index];const bool pbr=owner->isPbr[index];
                auto& pipeline=pbr?owner->pbr:owner->legacy;
                list->SetPipelineState(pipeline.pipeline());list->SetGraphicsRootSignature(pipeline.root());
                list->SetGraphicsRootDescriptorTable(TerrainGraphicsPipeline::textureRoot,
                    owner->resources.materialSrv(mDevice.Get(),draw.materialBatch));
                list->SetGraphicsRootDescriptorTable(TerrainGraphicsPipeline::samplerRoot,
                    owner->resources.materialSampler(mDevice.Get(),draw.materialBatch));
                if(pbr)list->SetGraphicsRootConstantBufferView(TerrainGraphicsPipeline::constantRoot,
                    owner->pbrConstants->GetGPUVirtualAddress()+index*PbrTerrainDrawConstants::stride);
                else list->SetGraphicsRoot32BitConstants(TerrainGraphicsPipeline::constantRoot,
                    TerrainGraphicsPipeline::constantWords,owner->constants[index].data(),0);
                list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
            }
        }
        return true;
    }
    bool recordGrass(ID3D12GraphicsCommandList* list)
    {
        if(!mCreated || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT)return false;
        for(const auto& owner:mGrass)if(!owner->record(list))return false;
        return true;
    }
    bool recordTrees(ID3D12GraphicsCommandList* list)
    {
        if(!mCreated || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT)return false;
        for(const auto& owner:mTrees)
        {
            if(!owner->resources.recordUploads(list))return false;
            list->SetPipelineState(owner->pipeline.pipeline());list->SetGraphicsRootSignature(owner->pipeline.root());
            ID3D12DescriptorHeap* heaps[]{owner->resources.srvHeap(),owner->resources.samplerHeap()};
            list->SetDescriptorHeaps(2,heaps);
            list->SetGraphicsRootDescriptorTable(TreeGraphicsPipeline::textureRoot,
                owner->resources.srvHeap()->GetGPUDescriptorHandleForHeapStart());
            list->SetGraphicsRootDescriptorTable(TreeGraphicsPipeline::samplerRoot,
                owner->resources.samplerHeap()->GetGPUDescriptorHandleForHeapStart());
            for(std::size_t index=0;index<owner->resources.draws().size();++index)
            {
                list->SetGraphicsRoot32BitConstants(TreeGraphicsPipeline::constantRoot,
                    TreeGraphicsPipeline::constantWords,owner->constants[index].data(),0);
                const auto& draw=owner->resources.draws()[index];
                list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
            }
        }
        return true;
    }
};
}
