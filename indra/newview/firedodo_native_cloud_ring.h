// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_cloud_renderer.h"
#include <array>
#include <memory>

namespace firedodo_native
{
class CloudRendererRing;
struct CloudRenderTicket
{
    const CloudRendererRing* owner=nullptr;
    std::uint64_t generation=0;
    unsigned slot=0;
};

// Up to three independent offscreen cloud renderers on one direct queue. This
// is deliberately separate from the whole-frame FrameRing: it owns no DLSS
// history, presentation or scene-pass ordering. A ticket protects slot identity,
// not GPU completion. Append consumers before submit, then poll/wait and release.
class CloudRendererRing
{
    enum class Phase { Unused, Free, Recording, Submitted, Complete, Poisoned };
    struct Slot
    {
        std::unique_ptr<CloudRenderer> renderer;
        Phase phase=Phase::Unused;
        std::uint64_t generation=0;
    };
    std::array<Slot,3> mSlots;
    unsigned mCount=0;
    std::uint64_t mGeneration=0;
    Slot* find(CloudRenderTicket ticket)
    {
        if(ticket.owner!=this || !ticket.generation || ticket.slot>=mCount) return nullptr;
        auto& slot=mSlots[ticket.slot];
        return slot.generation==ticket.generation && slot.phase!=Phase::Free && slot.phase!=Phase::Unused?&slot:nullptr;
    }
    const Slot* find(CloudRenderTicket ticket) const
    { return const_cast<CloudRendererRing*>(this)->find(ticket); }
public:
    static constexpr unsigned capacity=3;
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,unsigned slots,
        const CloudPipelineConfig& config,const SkyTextureSnapshot& current,const SkyTextureSnapshot& next)
    {
        if(mCount) return E_UNEXPECTED;
        if(!slots || slots>capacity) return E_INVALIDARG;
        std::array<std::unique_ptr<CloudRenderer>,capacity> candidates;
        for(unsigned n=0;n<slots;++n) {
            candidates[n]=std::make_unique<CloudRenderer>();
            const HRESULT hr=candidates[n]->create(device,queue,config,current,next);
            if(FAILED(hr)) return hr;
        }
        for(unsigned n=0;n<slots;++n) {
            mSlots[n].renderer=std::move(candidates[n]); mSlots[n].phase=Phase::Free;
        }
        mCount=slots; return S_OK;
    }
    HRESULT begin(unsigned index,const CloudFrameView& view,const SkyTextureSnapshot& current,
        const SkyTextureSnapshot& next,const std::vector<SkyGeometrySource>& dome,
        const SkyUniformSnapshot& uniforms,CloudRenderTicket& ticket)
    {
        ticket={};
        if(index>=mCount) return E_INVALIDARG;
        auto& slot=mSlots[index];
        if(slot.phase!=Phase::Free) return E_PENDING;
        if(mGeneration==std::numeric_limits<std::uint64_t>::max()-1) return E_UNEXPECTED;
        const HRESULT hr=slot.renderer->record(view,current,next,dome,uniforms);
        if(FAILED(hr)) {
            if(slot.renderer->poisoned()) slot.phase=Phase::Poisoned;
            return hr;
        }
        slot.phase=Phase::Recording; slot.generation=++mGeneration;
        ticket={this,slot.generation,index}; return S_OK;
    }
    ID3D12GraphicsCommandList* consumerCommands(CloudRenderTicket ticket) const
    {
        const auto* slot=find(ticket);
        return slot && slot->phase==Phase::Recording?slot->renderer->readbackCommands():nullptr;
    }
    ID3D12Resource* output(CloudRenderTicket ticket,unsigned plane) const
    {
        const auto* slot=find(ticket);
        return slot && slot->phase!=Phase::Poisoned?slot->renderer->output(plane):nullptr;
    }
    HRESULT submit(CloudRenderTicket ticket)
    {
        auto* slot=find(ticket);
        if(!slot || slot->phase!=Phase::Recording) return E_INVALIDARG;
        const HRESULT hr=slot->renderer->submit();
        slot->phase=FAILED(hr)?Phase::Poisoned:Phase::Submitted; return hr;
    }
    HRESULT ready(CloudRenderTicket ticket)
    {
        auto* slot=find(ticket);
        if(!slot || (slot->phase!=Phase::Submitted && slot->phase!=Phase::Complete)) return E_INVALIDARG;
        if(slot->phase==Phase::Complete) return S_OK;
        const HRESULT hr=slot->renderer->ready();
        if(SUCCEEDED(hr)) slot->phase=Phase::Complete;
        else if(slot->renderer->poisoned()) slot->phase=Phase::Poisoned;
        return hr;
    }
    HRESULT wait(CloudRenderTicket ticket,DWORD timeout=5000)
    {
        auto* slot=find(ticket);
        if(!slot || (slot->phase!=Phase::Submitted && slot->phase!=Phase::Complete)) return E_INVALIDARG;
        if(slot->phase==Phase::Complete) return S_OK;
        const HRESULT hr=slot->renderer->wait(timeout);
        if(SUCCEEDED(hr)) slot->phase=Phase::Complete;
        else if(slot->renderer->poisoned()) slot->phase=Phase::Poisoned;
        return hr;
    }
    HRESULT release(CloudRenderTicket ticket)
    {
        auto* slot=find(ticket); if(!slot) return E_INVALIDARG;
        const HRESULT hr=ready(ticket); if(FAILED(hr)) return hr;
        slot->phase=Phase::Free; return S_OK;
    }
};
}
