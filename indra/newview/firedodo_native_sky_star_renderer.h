// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_star.h"
#include "firedodo_native_sky_star_resources.h"
#include "firedodo_native_sky_star_targets.h"
#include "firedodo_native_cloud_commands.h"
#include <memory>

namespace firedodo_native
{
// One-in-flight, offscreen star renderer.  It owns the immutable PSO and all
// persistent draw resources, but never presents, waits implicitly or touches
// viewer globals.  Completed outputs remain in COPY_SOURCE for composition or
// diagnostic readback by the caller.
class SkyStarRenderer
{
    struct State {
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        SkyStarPipelineConfig config;
        SkyStarGraphicsPipeline pipeline;
        CloudCommandContext commands;
        SkyStarTexture texture;
        SkyStarGeometryBuffer geometry;
        SkyStarTargetSet targets;
        D3D12_STATIC_SAMPLER_DESC sampler={};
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
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,const SkyStarPipelineConfig& config,
        const SkyTextureSnapshot& bloom,std::string* diagnostics=nullptr)
    {
        if(m) return E_UNEXPECTED;
        if(!device || !config.valid()) return E_INVALIDARG;
        auto candidate=std::make_unique<State>(); candidate->device=device; candidate->config=config;
        HRESULT hr=candidate->commands.create(device,queue); if(FAILED(hr)) return hr;
        hr=candidate->texture.prepare(device,bloom); if(FAILED(hr)) return hr;
        candidate->sampler=makeSkyStarStaticSampler(*candidate->texture.sampler());
        hr=candidate->pipeline.create(device,config,candidate->sampler,diagnostics); if(FAILED(hr)) return hr;
        m=std::move(candidate); return S_OK;
    }
    HRESULT record(const SkyStarDrawInput& input,const std::array<float,4>& clear={0,0,0,0})
    {
        if(!m || m->poisoned) return E_UNEXPECTED;
        HRESULT hr=m->commands.ready(); if(FAILED(hr)) return hr;
        m->output=false;
        if(!input.valid()) return E_INVALIDARG;
        for(float value:clear) if(!std::isfinite(value)) return E_INVALIDARG;
        const auto requested=makeSkyStarStaticSampler(*input.bloom);
        if(requested.Filter!=m->sampler.Filter || requested.AddressU!=m->sampler.AddressU ||
            requested.AddressV!=m->sampler.AddressV || requested.MaxLOD!=m->sampler.MaxLOD) return E_INVALIDARG;
        hr=m->texture.prepare(m->device.Get(),*input.bloom); if(FAILED(hr)) return hr;
        hr=m->geometry.prepare(m->device.Get(),*input.geometry); if(FAILED(hr)) return hr;
        const auto before=m->targets.generations();
        hr=m->targets.prepare(m->device.Get(),m->config,input.state.viewport.width,input.state.viewport.height);
        if(FAILED(hr)) return hr;
        const bool fresh=before!=m->targets.generations();
        hr=m->commands.begin(m->pipeline.pipeline()); if(FAILED(hr)) return hr;
        m->poisoned=true;
        auto* fence=m->commands.fence(); const auto value=m->commands.recordingValue();
        if(FAILED(hr=m->targets.reserve(fence,value)) || FAILED(hr=m->texture.reserve(fence,value)) ||
            FAILED(hr=m->geometry.reserve(fence,value))) return hr;
        auto* list=m->commands.list(); const unsigned count=m->config.targets();
        D3D12_CPU_DESCRIPTOR_HANDLE handles[4]={};
        for(unsigned n=0;n<m->targets.planes();++n) {
            const auto state=n==count?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET;
            if(!fresh) transition(list,m->targets.resource(n),D3D12_RESOURCE_STATE_COPY_SOURCE,state);
            if(n<count) { handles[n]=m->targets.rtv(n); auto clearValue=clear;
                if(n==3 && m->config.layout!=CloudTargetLayout::FloatDiagnostic &&
                   !m->config.preserveEmissiveAlpha) clearValue[3]=1;
                list->ClearRenderTargetView(handles[n],clearValue.data(),0,nullptr); }
        }
        const auto depth=m->targets.dsv();
        if(m->config.depth) list->ClearDepthStencilView(depth,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
        list->OMSetRenderTargets(count,handles,FALSE,m->config.depth?&depth:nullptr);
        list->SetGraphicsRootSignature(m->pipeline.root());
        if(FAILED(hr=m->texture.record(list)) || FAILED(hr=m->geometry.record(list))) return hr;
        std::array<float,32> matrices{};
        std::copy(input.state.clip.values.begin(),input.state.clip.values.end(),matrices.begin());
        std::copy(input.state.texture.values.begin(),input.state.texture.values.end(),matrices.begin()+16);
        const float parameters[4]={input.state.time,input.state.customAlpha,input.state.blendFactor,0};
        list->SetGraphicsRoot32BitConstants(SkyStarGraphicsPipeline::matrixRoot,32,matrices.data(),0);
        list->SetGraphicsRoot32BitConstants(SkyStarGraphicsPipeline::parameterRoot,4,parameters,0);
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(input.state.viewport.width),
            static_cast<float>(input.state.viewport.height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(input.state.viewport.width),static_cast<LONG>(input.state.viewport.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        if(FAILED(hr=m->geometry.draw(list))) return hr;
        for(unsigned n=0;n<m->targets.planes();++n)
            transition(list,m->targets.resource(n),n==count?D3D12_RESOURCE_STATE_DEPTH_WRITE:
                D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        m->poisoned=false; m->output=true; m->recorded=true; return S_OK;
    }
    ID3D12GraphicsCommandList* readbackCommands() const
        { return m && !m->poisoned && m->recorded?m->commands.list():nullptr; }
    ID3D12Resource* output(unsigned n) const
        { return m && !m->poisoned && m->output?m->targets.resource(n):nullptr; }
    unsigned targetGenerations() const { return m?m->targets.generations():0; }
    unsigned textureUploads() const { return m?m->texture.uploads():0; }
    unsigned geometryUploads() const { return m?m->geometry.uploads():0; }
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
        const HRESULT texture=m->texture.retire(); if(FAILED(texture)) return texture;
        return m->geometry.retire();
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
