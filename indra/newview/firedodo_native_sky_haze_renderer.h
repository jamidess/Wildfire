// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_haze_pipeline.h"
#include "firedodo_native_sky_haze_buffer.h"
#include "firedodo_native_sky_haze_textures.h"
#include "firedodo_native_sky_haze_targets.h"
#include "firedodo_native_cloud_commands.h"
#include "firedodo_native_cloud_geometry.h"
#include "firedodo_native_cloud_renderer.h"
#include <memory>

namespace firedodo_native
{
// One-in-flight, offscreen non-HDRI haze renderer. It never presents or mutates
// viewer globals. Outputs end in COPY_SOURCE after exact fence-owned recording.
class SkyHazeRenderer
{
    struct State {
        Microsoft::WRL::ComPtr<ID3D12Device> device; SkyHazePipelineConfig config;
        SkyHazeGraphicsPipeline pipeline; CloudCommandContext commands; SkyHazeTexturePair textures;
        CloudGeometryBuffer geometry; SkyHazeParameterBuffer parameters; SkyHazeTargetSet targets;
        D3D12_STATIC_SAMPLER_DESC samplers[2]={}; bool poisoned=false,output=false,recorded=false;
    };
    std::unique_ptr<State> m;
    static D3D12_STATIC_SAMPLER_DESC sampler(const D3D12_SAMPLER_DESC& s,unsigned n) { D3D12_STATIC_SAMPLER_DESC d={};
        d.Filter=s.Filter; d.AddressU=s.AddressU; d.AddressV=s.AddressV; d.AddressW=s.AddressW;
        d.MaxAnisotropy=s.MaxAnisotropy; d.ComparisonFunc=s.ComparisonFunc; d.MinLOD=s.MinLOD; d.MaxLOD=s.MaxLOD;
        d.ShaderRegister=n; return d; }
    static void barrier(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to) {
        D3D12_RESOURCE_BARRIER b={}; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to}; list->ResourceBarrier(1,&b); }
public:
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,const SkyHazePipelineConfig& config,
        const SkyTextureSnapshot& rainbow,const SkyTextureSnapshot& halo,std::string* diagnostics=nullptr)
    {
        if(m) return E_UNEXPECTED; if(!device || !config.valid()) return E_INVALIDARG;
        auto candidate=std::make_unique<State>(); candidate->device=device; candidate->config=config;
        HRESULT hr=candidate->commands.create(device,queue); if(FAILED(hr)) return hr;
        hr=candidate->textures.prepare(device,rainbow,halo); if(FAILED(hr)) return hr;
        for(unsigned n=0;n<2;++n) candidate->samplers[n]=sampler(*candidate->textures.sampler(n),n);
        hr=candidate->pipeline.create(device,config,candidate->samplers,diagnostics); if(FAILED(hr)) return hr;
        hr=candidate->parameters.create(device); if(FAILED(hr)) return hr; m=std::move(candidate); return S_OK;
    }
    HRESULT record(const CloudFrameView& view,const SkyTextureSnapshot& rainbow,const SkyTextureSnapshot& halo,
        const std::vector<SkyGeometrySource>& dome,const SkyUniformSnapshot& uniforms)
    {
        if(!m || m->poisoned) return E_UNEXPECTED; HRESULT hr=m->commands.ready(); if(FAILED(hr)) return hr;
        m->output=false; if(!view.valid()) return E_INVALIDARG;
        hr=m->textures.prepare(m->device.Get(),rainbow,halo); if(FAILED(hr)) return hr;
        for(unsigned n=0;n<2;++n) { const auto s=sampler(*m->textures.sampler(n),n); const auto& original=m->samplers[n];
            if(s.Filter!=original.Filter || s.AddressU!=original.AddressU || s.AddressV!=original.AddressV ||
                s.MaxLOD!=original.MaxLOD) return E_INVALIDARG; }
        hr=m->geometry.prepare(m->device.Get(),dome); if(FAILED(hr)) return hr;
        hr=m->parameters.update(uniforms); if(FAILED(hr)) return hr;
        const auto before=m->targets.generations(); hr=m->targets.prepare(m->device.Get(),m->config,view.width,
            view.height+view.topPadding); if(FAILED(hr)) return hr; const bool fresh=before!=m->targets.generations();
        hr=m->commands.begin(m->pipeline.pipeline()); if(FAILED(hr)) return hr; m->poisoned=true;
        auto* fence=m->commands.fence(); const auto value=m->commands.recordingValue();
        if(FAILED(hr=m->targets.reserve(fence,value)) || FAILED(hr=m->textures.reserve(fence,value)) ||
            FAILED(hr=m->geometry.reserve(fence,value)) || FAILED(hr=m->parameters.reserve(fence,value))) return hr;
        auto* list=m->commands.list(); const auto count=m->config.targets(); D3D12_CPU_DESCRIPTOR_HANDLE handles[4]={};
        for(unsigned n=0;n<m->targets.planes();++n) { const auto state=n==count?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET;
            if(!fresh) barrier(list,m->targets.resource(n),D3D12_RESOURCE_STATE_COPY_SOURCE,state);
            if(n<count) { handles[n]=m->targets.rtv(n); auto clear=view.clear;
                if(n==3 && m->config.layout!=CloudTargetLayout::FloatDiagnostic &&
                   !m->config.preserveEmissiveAlpha) clear[3]=1;
                list->ClearRenderTargetView(handles[n],clear.data(),0,nullptr); } }
        const auto depth=m->targets.dsv(); if(m->config.depth) list->ClearDepthStencilView(depth,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
        list->OMSetRenderTargets(count,handles,FALSE,m->config.depth?&depth:nullptr);
        list->SetGraphicsRootSignature(m->pipeline.root()); if(FAILED(hr=m->textures.record(list))) return hr;
        list->SetGraphicsRoot32BitConstants(SkyHazeGraphicsPipeline::transformRoot,16,view.transform.data(),0);
        list->SetGraphicsRootConstantBufferView(SkyHazeGraphicsPipeline::parameterRoot,m->parameters.address());
        D3D12_VIEWPORT vp={0,static_cast<float>(view.topPadding),static_cast<float>(view.width),static_cast<float>(view.height),0,1};
        D3D12_RECT sc={0,static_cast<LONG>(view.topPadding),static_cast<LONG>(view.width),static_cast<LONG>(view.height+view.topPadding)};
        list->RSSetViewports(1,&vp); list->RSSetScissorRects(1,&sc); if(FAILED(hr=m->geometry.record(list))) return hr;
        for(unsigned n=0;n<m->targets.planes();++n) barrier(list,m->targets.resource(n),
            n==count?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        m->poisoned=false; m->output=true; m->recorded=true; return S_OK;
    }
    ID3D12GraphicsCommandList* readbackCommands() const { return m && !m->poisoned && m->recorded?m->commands.list():nullptr; }
    ID3D12Resource* output(unsigned n) const { return m && !m->poisoned && m->output?m->targets.resource(n):nullptr; }
    unsigned targetGenerations() const { return m?m->targets.generations():0; }
    unsigned textureUploads() const { return m?m->textures.uploads():0; }
    unsigned geometryUploads() const { return m?m->geometry.uploads():0; }
    bool poisoned() const { return m && (m->poisoned || m->commands.poisoned()); }
    HRESULT submit() { if(!m || m->poisoned || !m->recorded) return E_UNEXPECTED; m->recorded=false;
        const HRESULT hr=m->commands.submit(); if(FAILED(hr)) { m->poisoned=true; m->output=false; } return hr; }
    HRESULT ready() { if(!m || m->poisoned || !m->output || m->recorded) return E_UNEXPECTED;
        const HRESULT hr=m->commands.ready(); if(FAILED(hr)) { if(m->commands.poisoned()) { m->poisoned=true; m->output=false; } return hr; }
        return m->textures.retire(); }
    HRESULT wait(DWORD timeout=5000) { if(!m || m->poisoned || !m->output || m->recorded) return E_UNEXPECTED;
        const HRESULT hr=m->commands.wait(timeout); if(FAILED(hr)) { if(m->commands.poisoned()) { m->poisoned=true; m->output=false; } return hr; }
        return ready(); }
};
}
