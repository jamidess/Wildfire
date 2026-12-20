// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_cloud_commands.h"
#include "firedodo_native_tree_resources.h"
#include "firedodo_native_tree_pipeline.h"
#include "firedodo_native_terrain_targets.h"
#include "firedodo_native_terrain_snapshot.h"

#include <cstring>
#include <memory>

namespace firedodo_native
{
inline bool sameTreeContent(const TreeSnapshot& a,const TreeSnapshot& b)
{
    if(!a.ready() || !b.ready() || a.identity().resource!=b.identity().resource ||
       a.material().textureMatrix!=b.material().textureMatrix ||
       a.material().alphaCutoff!=b.material().alphaCutoff ||
       a.vertices().size()!=b.vertices().size() || a.indices()!=b.indices() ||
       a.draws().size()!=b.draws().size() ||
       a.texture().resource!=b.texture().resource ||
       skyTextureContentRevision(a.texture())!=skyTextureContentRevision(b.texture())) return false;
    if(!a.vertices().empty() && std::memcmp(a.vertices().data(),b.vertices().data(),
        a.vertices().size()*sizeof(TreeVertex))) return false;
    for(std::size_t index=0;index<a.draws().size();++index)
    {
        const auto& x=a.draws()[index]; const auto& y=b.draws()[index];
        if(x.resource!=y.resource || x.revision!=y.revision || x.firstVertex!=y.firstVertex ||
           x.vertexCount!=y.vertexCount || x.firstIndex!=y.firstIndex ||
           x.indexCount!=y.indexCount || x.model!=y.model ||
           x.previousModel!=y.previousModel || x.historyValid!=y.historyValid) return false;
    }
    return true;
}

// One-in-flight offscreen renderer for the classic LLVOTree path.  It owns no
// OpenGL objects and leaves all color/depth planes in COPY_SOURCE after record.
class TreeRenderer
{
    struct State
    {
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        TerrainPipelineConfig config;
        TreeGraphicsPipeline pipeline;
        CloudCommandContext commands;
        TreeResourceSet resources;
        TerrainTargetSet targets;
        TreeSnapshot source;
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
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,
        const TerrainPipelineConfig& config,const TreeSnapshot& initial,
        std::string* diagnostics=nullptr)
    {
        if(m) return E_UNEXPECTED;
        if(!device || !queue || !config.valid() || !initial.ready()) return E_INVALIDARG;
        auto candidate=std::make_unique<State>(); candidate->device=device; candidate->config=config;
        HRESULT hr=candidate->commands.create(device,queue); if(FAILED(hr)) return hr;
        hr=candidate->pipeline.create(device,config,diagnostics); if(FAILED(hr)) return hr;
        hr=candidate->resources.create(device,initial); if(FAILED(hr)) return hr;
        candidate->source=initial; candidate->resourceBuilds=1; m=std::move(candidate); return S_OK;
    }
    HRESULT record(const TreeSnapshot& source,const TreeFrameView& view)
    {
        if(!m || m->poisoned) return E_UNEXPECTED;
        HRESULT hr=m->commands.ready(); if(FAILED(hr)) return hr;
        m->resources.retireUploads(); m->output=false;
        if(!source.ready() || !view.valid(source.draws().size())) return E_INVALIDARG;
        if(!sameTreeContent(source,m->source))
        {
            TreeResourceSet candidate; hr=candidate.create(m->device.Get(),source);
            if(FAILED(hr)) return hr;
            m->resources=std::move(candidate); m->source=source; ++m->resourceBuilds;
        }
        const auto prior=m->targets.generations();
        hr=m->targets.prepare(m->device.Get(),m->config,view.width,view.height); if(FAILED(hr)) return hr;
        const bool fresh=prior!=m->targets.generations();
        hr=m->commands.begin(m->pipeline.pipeline()); if(FAILED(hr)) return hr;
        m->poisoned=true; auto* list=m->commands.list();
        hr=m->targets.reserve(m->commands.fence(),m->commands.recordingValue()); if(FAILED(hr)) return hr;
        const unsigned count=m->config.targets(); D3D12_CPU_DESCRIPTOR_HANDLE handles[4]={};
        for(unsigned index=0;index<m->targets.planes();++index)
        {
            const bool depth=index==count;
            if(!fresh) transition(list,m->targets.resource(index),D3D12_RESOURCE_STATE_COPY_SOURCE,
                depth?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET);
            if(!depth)
            {
                handles[index]=m->targets.rtv(index);
                list->ClearRenderTargetView(handles[index],view.clear.data(),0,nullptr);
            }
        }
        const auto dsv=m->targets.dsv();
        list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
        list->OMSetRenderTargets(count,handles,FALSE,&dsv);
        list->SetGraphicsRootSignature(m->pipeline.root());
        if(!m->resources.recordUploads(list)) return E_UNEXPECTED;
        ID3D12DescriptorHeap* heaps[]={m->resources.srvHeap(),m->resources.samplerHeap()};
        list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootDescriptorTable(TreeGraphicsPipeline::textureRoot,
            m->resources.srvHeap()->GetGPUDescriptorHandleForHeapStart());
        list->SetGraphicsRootDescriptorTable(TreeGraphicsPipeline::samplerRoot,
            m->resources.samplerHeap()->GetGPUDescriptorHandleForHeapStart());
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(view.width),static_cast<float>(view.height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(view.width),static_cast<LONG>(view.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        for(std::size_t index=0;index<m->resources.draws().size();++index)
        {
            std::array<float,TreeGraphicsPipeline::constantWords> constants{};
            std::copy(view.matrices[index].modelViewProjection.begin(),
                view.matrices[index].modelViewProjection.end(),constants.begin());
            std::copy(view.matrices[index].modelView.begin(),view.matrices[index].modelView.end(),
                constants.begin()+16);
            std::copy(view.matrices[index].normalTransform.begin(),
                view.matrices[index].normalTransform.end(),constants.begin()+32);
            std::copy_n(source.material().textureMatrix.begin(),4,constants.begin()+44);
            std::copy_n(source.material().textureMatrix.begin()+4,4,constants.begin()+48);
            constants[52]=source.material().alphaCutoff;
            list->SetGraphicsRoot32BitConstants(TreeGraphicsPipeline::constantRoot,
                TreeGraphicsPipeline::constantWords,constants.data(),0);
            const auto& draw=m->resources.draws()[index];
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
    unsigned resourceBuilds() const { return m?m->resourceBuilds:0; }
    unsigned targetGenerations() const { return m?m->targets.generations():0; }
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
