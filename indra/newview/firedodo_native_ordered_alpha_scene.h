// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_alpha_scene_recording.h"
#include <array>
#include <memory>
#include <vector>
#include <wrl/client.h>

namespace firedodo_native
{
// One resource bank per shader family and GL invocation, with a small run tape
// preserving the original sorted stream. Rigged and static invocations append
// in their actual order. Runs never duplicate textures or compile extra shaders.
class OrderedAlphaSceneRecording final:public AlphaSceneRecording
{
    struct Packet
    {
        std::array<std::unique_ptr<AlphaSceneRecording>,4> families;
        std::vector<AlphaSceneRun> runs;
    };
    std::vector<Packet> mPackets;
    bool mRecorded=false;
public:
    bool append(std::unique_ptr<AlphaSceneRecording> simple,
        std::unique_ptr<AlphaSceneRecording> legacy,const std::vector<AlphaSceneRun>& runs,
        std::unique_ptr<AlphaSceneRecording> pbr=nullptr,
        std::unique_ptr<AlphaSceneRecording> glow=nullptr)
    {
        if(mRecorded || runs.empty() || (!simple && !legacy && !pbr && !glow)) return false;
        std::array<AlphaSceneRecording*,4> families{{simple.get(),legacy.get(),pbr.get(),glow.get()}};
        const auto* first=simple?simple.get():(legacy?legacy.get():(pbr?pbr.get():glow.get()));
        for(const auto* family:families) if(family)
        {
            if(!family->ready() || family->recorded() || !family->drawCount() ||
               family->frame()!=first->frame() || family->extent().width!=first->extent().width ||
               family->extent().height!=first->extent().height) return false;
        }
        if(ready() && (frame()!=first->frame() || extent().width!=first->extent().width ||
            extent().height!=first->extent().height)) return false;
        std::array<std::size_t,4> next{};
        for(const auto& run:runs)
        {
            const auto index=static_cast<std::size_t>(run.family);
            if(index>=families.size() || !families[index] || !run.count ||
               run.first!=next[index] || run.count>families[index]->drawCount()-next[index]) return false;
            next[index]+=run.count;
        }
        for(std::size_t index=0;index<families.size();++index)
            if(next[index]!=(families[index]?families[index]->drawCount():0)) return false;
        Packet packet; packet.runs=runs;
        packet.families[0]=std::move(simple); packet.families[1]=std::move(legacy);
        packet.families[2]=std::move(pbr); packet.families[3]=std::move(glow);
        mPackets.push_back(std::move(packet)); return true;
    }
    bool ready() const override { return !mPackets.empty(); }
    bool recorded() const override { return mRecorded; }
    const AlphaSceneRecording* first() const
    {
        if(!ready()) return nullptr;
        for(const auto& family:mPackets.front().families) if(family) return family.get();
        return nullptr;
    }
    bool matchesDevice(ID3D12Device* device) const override
    {
        if(!ready()) return false;
        for(const auto& packet:mPackets) for(const auto& family:packet.families)
            if(family && !family->matchesDevice(device)) return false;
        return true;
    }
    Id frame() const override { return first()?first()->frame():0; }
    Extent extent() const override { return first()?first()->extent():Extent{}; }
    std::size_t drawCount() const override
    {
        std::size_t count=0; for(const auto& packet:mPackets) for(const auto& family:packet.families)
            if(family) count+=family->drawCount(); return count;
    }
    std::size_t fullbrightCount() const override
    {
        std::size_t count=0; for(const auto& packet:mPackets) for(const auto& family:packet.families)
            if(family) count+=family->fullbrightCount(); return count;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height) override
    {
        if(!ready() || mRecorded) return E_UNEXPECTED;
        if(!list || !color || !depth || color==depth || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
           width!=extent().width || height!=extent().height) return E_INVALIDARG;
        Microsoft::WRL::ComPtr<ID3D12Device> device,listDevice,depthDevice;
        if(FAILED(color->GetDevice(IID_PPV_ARGS(&device))) || !matchesDevice(device.Get()) ||
           FAILED(list->GetDevice(IID_PPV_ARGS(&listDevice))) || !matchesDevice(listDevice.Get()) ||
           FAILED(depth->GetDevice(IID_PPV_ARGS(&depthDevice))) || !matchesDevice(depthDevice.Get())) return E_INVALIDARG;
        const auto colorDesc=color->GetDesc(),depthDesc=depth->GetDesc();
        const auto sameExtent=[&](const D3D12_RESOURCE_DESC& desc) {
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Width==width &&
                desc.Height==height && desc.DepthOrArraySize==1 && desc.MipLevels==1 && desc.SampleDesc.Count==1;
        };
        if(!sameExtent(colorDesc) || !sameExtent(depthDesc) || colorDesc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
           (depthDesc.Format!=DXGI_FORMAT_D32_FLOAT && depthDesc.Format!=DXGI_FORMAT_R32_TYPELESS) ||
           !(colorDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
           !(depthDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) return E_INVALIDARG;
        for(const auto& packet:mPackets) for(const auto& family:packet.families)
            if(family && (!family->ready() || family->recorded())) return E_UNEXPECTED;
        mRecorded=true;
        for(auto& packet:mPackets) for(const auto& run:packet.runs)
        {
            const auto hr=packet.families[static_cast<std::size_t>(run.family)]->recordRange(
                list,color,depth,width,height,run.first,run.count);
            if(FAILED(hr)) return hr;
        }
        return S_OK;
    }
    HRESULT recordRange(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height,std::size_t firstDraw,std::size_t count) override
    {
        if(firstDraw || count!=drawCount()) return E_INVALIDARG;
        return record(list,color,depth,width,height);
    }
};
}
