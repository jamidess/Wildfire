// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_cloud_commands.h"
#include "firedodo_native_terrain_resources.h"
#include "firedodo_native_terrain_snapshot.h"
#include "firedodo_native_terrain_targets.h"

#include <cmath>
#include <cstring>
#include <memory>

namespace firedodo_native
{
inline bool sameTerrainMaterial(const TerrainMaterialState& a,const TerrainMaterialState& b)
{
    if(a.mode!=b.mode || a.paint!=b.paint || a.pbrDetailMode!=b.pbrDetailMode
        || a.pbrPlanarSampleCount!=b.pbrPlanarSampleCount
        || a.pbrTriplanarBlendFactor!=b.pbrTriplanarBlendFactor
        || a.legacyDetailScale!=b.legacyDetailScale || a.pbrDetailScale!=b.pbrDetailScale
        || a.regionScale!=b.regionScale || a.objectPlaneS!=b.objectPlaneS
        || a.objectPlaneT!=b.objectPlaneT || a.parcelOwnershipOverlay!=b.parcelOwnershipOverlay) return false;
    for(unsigned index=0;index<a.slots.size();++index)
    {
        const auto& x=a.slots[index]; const auto& y=b.slots[index];
        if(x.baseColor!=y.baseColor || x.metallic!=y.metallic || x.roughness!=y.roughness
            || x.emissive!=y.emissive || x.minimumAlpha!=y.minimumAlpha || x.offset!=y.offset
            || x.scale!=y.scale || x.rotation!=y.rotation) return false;
    }
    return true;
}

inline bool sameTerrainResourceContent(const TerrainSnapshot& a,const TerrainSnapshot& b)
{
    if(!a.ready() || !b.ready() || a.identity().resource!=b.identity().resource
        || a.materialBatchCount()!=b.materialBatchCount()
        || a.vertices().size()!=b.vertices().size() || a.indices()!=b.indices()
        || a.draws().size()!=b.draws().size()) return false;
    if(!a.vertices().empty() && std::memcmp(a.vertices().data(),b.vertices().data(),
        a.vertices().size()*sizeof(TerrainVertex))) return false;
    for(std::size_t batch=0;batch<a.materialBatchCount();++batch)
    {
        if(!sameTerrainMaterial(a.materialAt(batch),b.materialAt(batch)) ||
           a.texturesAt(batch).size()!=b.texturesAt(batch).size()) return false;
        for(std::size_t index=0;index<a.texturesAt(batch).size();++index)
        {
            const auto& x=a.texturesAt(batch)[index]; const auto& y=b.texturesAt(batch)[index];
            if(x.resource!=y.resource || terrainTextureContentRevision(x)!=terrainTextureContentRevision(y)) return false;
        }
    }
    for(unsigned index=0;index<a.draws().size();++index)
    {
        const auto& x=a.draws()[index]; const auto& y=b.draws()[index];
        if(x.resource!=y.resource || x.revision!=y.revision || x.firstIndex!=y.firstIndex
            || x.indexCount!=y.indexCount || x.model!=y.model || x.previousModel!=y.previousModel
            || x.historyValid!=y.historyValid || x.materialBatch!=y.materialBatch) return false;
    }
    return true;
}

// One-in-flight, offscreen legacy/PBR-terrain renderer. It consumes only the
// deep-owned snapshot and an exact matrix packet for every draw.  No viewer or
// GL globals are read, no implicit waits occur, and completed planes remain in
// COPY_SOURCE for composition or diagnostic readback.
class TerrainRenderer
{
    static bool validMaterials(const TerrainSnapshot& source,const TerrainPipelineConfig& config)
    {
        if(!source.ready() || !source.materialBatchCount()) return false;
        if(source.requiresEmissive() && !config.emissive) return false;
        for(const auto& draw:source.draws())
            if(draw.materialBatch>=source.materialBatchCount()) return false;
        return true;
    }
    struct State
    {
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        TerrainPipelineConfig config;
        TerrainGraphicsPipeline pipeline;
        TerrainGraphicsPipeline pbrPipeline;
        Microsoft::WRL::ComPtr<ID3D12Resource> pbrConstants;
        CloudCommandContext commands;
        TerrainResourceSet resources;
        TerrainTargetSet targets;
        TerrainSnapshot source;
        unsigned resourceBuilds=0;
        bool poisoned=false,output=false,recorded=false;
    };
    std::unique_ptr<State> m;
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to)
    {
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};
        list->ResourceBarrier(1,&barrier);
    }
public:
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,const TerrainPipelineConfig& config,
        const TerrainSnapshot& initial,std::string* diagnostics=nullptr)
    {
        if(m) return E_UNEXPECTED;
        if(!device || !queue || !config.valid() || !initial.ready()
            || !validMaterials(initial,config)) return E_INVALIDARG;
        auto candidate=std::make_unique<State>(); candidate->device=device; candidate->config=config;
        HRESULT hr=candidate->commands.create(device,queue); if(FAILED(hr)) return hr;
        hr=candidate->pipeline.create(device,config,diagnostics); if(FAILED(hr)) return hr;
        if(initial.hasPbrMaterials())
        {
            hr=candidate->pbrPipeline.create(device,config,diagnostics,TerrainMode::PbrMaterials);
            if(FAILED(hr)) return hr;
        }
        hr=candidate->resources.create(device,initial); if(FAILED(hr)) return hr;
        candidate->source=initial; candidate->resourceBuilds=1; m=std::move(candidate); return S_OK;
    }
    HRESULT record(const TerrainSnapshot& source,const TerrainFrameView& view)
    {
        if(!m || m->poisoned) return E_UNEXPECTED;
        HRESULT hr=m->commands.ready(); if(FAILED(hr)) return hr;
        m->resources.retireUploads(); m->output=false;
        if(!validMaterials(source,m->config)
            || !view.valid(source.draws().size())) return E_INVALIDARG;
        if(!sameTerrainResourceContent(source,m->source))
        {
            TerrainResourceSet candidate; hr=candidate.create(m->device.Get(),source); if(FAILED(hr)) return hr;
            m->resources=std::move(candidate); m->source=source; ++m->resourceBuilds;
        }
        if(source.hasPbrMaterials() && !m->pbrPipeline.pipeline())
        {
            hr=m->pbrPipeline.create(m->device.Get(),m->config,nullptr,TerrainMode::PbrMaterials);
            if(FAILED(hr)) return hr;
        }
        Microsoft::WRL::ComPtr<ID3D12Resource> pbrConstantsCandidate;
        if(source.hasPbrMaterials())
        {
            D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width=source.draws().size()*PbrTerrainDrawConstants::stride;
            desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
            desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            hr=m->device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&pbrConstantsCandidate));
            if(FAILED(hr)) return hr;
            void* mapped=nullptr; const D3D12_RANGE empty={0,0};
            hr=pbrConstantsCandidate->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
            for(std::size_t index=0;index<source.draws().size();++index)
            {
                const auto& material=source.materialAt(source.draws()[index].materialBatch);
                if(material.mode!=TerrainMode::PbrMaterials) continue;
                const PbrTerrainDrawConstants data(view.matrices[index],material);
                std::memcpy(static_cast<std::uint8_t*>(mapped)+index*PbrTerrainDrawConstants::stride,
                    data.data.data(),sizeof(data.data));
            }
            pbrConstantsCandidate->Unmap(0,nullptr);
        }
        // The previous command generation has retired before replacement;
        // every new draw's CBV remains owned until this generation retires.
        m->pbrConstants=std::move(pbrConstantsCandidate);
        const auto prior=m->targets.generations();
        hr=m->targets.prepare(m->device.Get(),m->config,view.width,view.height,
            DXGI_FORMAT_D32_FLOAT,&view.clear); if(FAILED(hr)) return hr;
        const bool fresh=prior!=m->targets.generations();
        hr=m->commands.begin(m->pipeline.pipeline()); if(FAILED(hr)) return hr;
        m->poisoned=true; auto* fence=m->commands.fence(); const auto value=m->commands.recordingValue();
        hr=m->targets.reserve(fence,value); if(FAILED(hr)) return hr;
        auto* list=m->commands.list(); const unsigned count=m->config.targets();
        D3D12_CPU_DESCRIPTOR_HANDLE handles[4]={};
        for(unsigned index=0;index<m->targets.planes();++index)
        {
            const bool depth=index==count;
            if(!fresh) transition(list,m->targets.resource(index),D3D12_RESOURCE_STATE_COPY_SOURCE,
                depth?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET);
            if(!depth) { handles[index]=m->targets.rtv(index);
                list->ClearRenderTargetView(handles[index],view.clear.data(),0,nullptr); }
        }
        const auto dsv=m->targets.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
        list->OMSetRenderTargets(count,handles,FALSE,&dsv);
        list->SetGraphicsRootSignature(m->pipeline.root());
        if(!m->resources.recordUploads(list)) return E_UNEXPECTED;
        ID3D12DescriptorHeap* heaps[]={m->resources.srvHeap(),m->resources.samplerHeap()};
        list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootDescriptorTable(TerrainGraphicsPipeline::textureRoot,
            m->resources.srvHeap()->GetGPUDescriptorHandleForHeapStart());
        list->SetGraphicsRootDescriptorTable(TerrainGraphicsPipeline::samplerRoot,
            m->resources.samplerHeap()->GetGPUDescriptorHandleForHeapStart());
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(view.width),static_cast<float>(view.height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(view.width),static_cast<LONG>(view.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        for(unsigned index=0;index<m->resources.draws().size();++index)
        {
            std::array<float,TerrainGraphicsPipeline::constantWords> constants{};
            std::copy(view.matrices[index].modelViewProjection.begin(),view.matrices[index].modelViewProjection.end(),constants.begin());
            std::copy(view.matrices[index].modelView.begin(),view.matrices[index].modelView.end(),constants.begin()+16);
            std::copy(view.matrices[index].normalTransform.begin(),view.matrices[index].normalTransform.end(),constants.begin()+32);
            const auto& draw=m->resources.draws()[index];
            const auto& material=source.materialAt(draw.materialBatch);
            const bool pbr=material.mode==TerrainMode::PbrMaterials;
            auto& pipeline=pbr?m->pbrPipeline:m->pipeline;
            list->SetPipelineState(pipeline.pipeline());
            list->SetGraphicsRootSignature(pipeline.root());
            std::copy(material.objectPlaneS.begin(),material.objectPlaneS.end(),constants.begin()+48);
            std::copy(material.objectPlaneT.begin(),material.objectPlaneT.end(),constants.begin()+52);
            list->SetGraphicsRootDescriptorTable(TerrainGraphicsPipeline::textureRoot,
                m->resources.materialSrv(m->device.Get(),draw.materialBatch));
            list->SetGraphicsRootDescriptorTable(TerrainGraphicsPipeline::samplerRoot,
                m->resources.materialSampler(m->device.Get(),draw.materialBatch));
            if(pbr)
                list->SetGraphicsRootConstantBufferView(TerrainGraphicsPipeline::constantRoot,
                    m->pbrConstants->GetGPUVirtualAddress()+UINT64(index)*PbrTerrainDrawConstants::stride);
            else list->SetGraphicsRoot32BitConstants(TerrainGraphicsPipeline::constantRoot,
                TerrainGraphicsPipeline::constantWords,constants.data(),0);
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        for(unsigned index=0;index<m->targets.planes();++index)
            transition(list,m->targets.resource(index),index==count?D3D12_RESOURCE_STATE_DEPTH_WRITE:
                D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        m->poisoned=false; m->output=true; m->recorded=true; return S_OK;
    }
    ID3D12GraphicsCommandList* readbackCommands() const
        { return m && !m->poisoned && m->recorded?m->commands.list():nullptr; }
    ID3D12Resource* output(unsigned index) const
        { return m && !m->poisoned && m->output?m->targets.resource(index):nullptr; }
    ID3D12Resource* depthOutput() const
        { return m && !m->poisoned && m->output?m->targets.depth():nullptr; }
    HRESULT snapshot(TerrainOutputSnapshot& output)
    {
        if(!m || m->poisoned || !m->output || !m->recorded) return E_UNEXPECTED;
        std::array<ID3D12Resource*,5> sources{};
        for(unsigned index=0;index<m->targets.planes();++index)
            sources[index]=m->targets.resource(index);
        HRESULT hr=output.create(m->device.Get(),m->config,sources.data(),m->targets.planes());
        if(FAILED(hr)) return hr;
        return output.record(m->commands.list(),sources.data(),m->targets.planes());
    }
    unsigned targetGenerations() const { return m?m->targets.generations():0; }
    unsigned resourceBuilds() const { return m?m->resourceBuilds:0; }
    bool emissive() const { return m && m->config.emissive; }
    bool poisoned() const { return m && (m->poisoned || m->commands.poisoned()); }
    HRESULT submit()
    {
        if(!m || m->poisoned || !m->recorded) return E_UNEXPECTED;
        m->recorded=false; const HRESULT hr=m->commands.submit();
        if(FAILED(hr)) { m->poisoned=true; m->output=false; } return hr;
    }
    HRESULT ready()
    {
        if(!m || m->poisoned || !m->output || m->recorded) return E_UNEXPECTED;
        const HRESULT hr=m->commands.ready();
        if(FAILED(hr)) { if(m->commands.poisoned()) { m->poisoned=true; m->output=false; } return hr; }
        m->resources.retireUploads(); return S_OK;
    }
    HRESULT wait(DWORD timeout=5000)
    {
        if(!m || m->poisoned || !m->output || m->recorded) return E_UNEXPECTED;
        const HRESULT hr=m->commands.wait(timeout);
        if(FAILED(hr)) { if(m->commands.poisoned()) { m->poisoned=true; m->output=false; } return hr; }
        return ready();
    }
};
}
