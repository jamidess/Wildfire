// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_admission.h"
#include "firedodo_native_terrain_snapshot.h"

#include <utility>

namespace firedodo_native
{
// Frame-bound, non-owning native-scene view of a completed terrain G-buffer.
// This is deferred input, not HDR scene color: consumers must perform native
// terrain lighting before resolve/compose.  Binding therefore never grants
// permission to feed diffuse directly to the emissive sky compositor.
class TerrainSceneInput
{
    const TerrainOutputSnapshot* mSnapshot=nullptr;
    Frame mFrame;
    Extent mExtent;
    std::uint32_t mCoverage=0;

    static bool compatible(const TerrainOutputSnapshot& snapshot,Extent extent)
    {
        if(!extent.valid() || !snapshot.ready() || snapshot.count()!=snapshot.config().targets()+1
            || snapshot.width()!=extent.width || snapshot.height()!=extent.height
            || snapshot.config().layout!=CloudTargetLayout::ViewerHDR) return false;
        const DXGI_FORMAT formats[]={DXGI_FORMAT_R8G8B8A8_UNORM,
            DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R16G16B16A16_UNORM};
        for(unsigned index=0;index<3;++index)
        {
            auto* resource=snapshot.resource(index); if(!resource) return false;
            const auto desc=resource->GetDesc();
            if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width!=extent.width
                || desc.Height!=extent.height || desc.Format!=formats[index]
                || !(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)) return false;
        }
        if(snapshot.config().emissive)
        {
            auto* resource=snapshot.resource(3); if(!resource) return false;
            const auto desc=resource->GetDesc();
            if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width!=extent.width
                || desc.Height!=extent.height || desc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT
                || !(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)) return false;
        }
        auto* depth=snapshot.depth(); if(!depth) return false;
        const auto desc=depth->GetDesc();
        return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Width==extent.width
            && desc.Height==extent.height && desc.Format==DXGI_FORMAT_R32_TYPELESS
            && (desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
    }
public:
    bool bind(const TerrainOutputSnapshot& snapshot,Frame frame,Extent extent,
        std::uint32_t coverage=Terrain)
    {
        if(mSnapshot || !frame.valid() || !coverage || (coverage&~knownCoverage) ||
           !compatible(snapshot,extent)) return false;
        mSnapshot=&snapshot; mFrame=frame; mExtent=extent; mCoverage=coverage; return true;
    }
    bool valid() const { return mSnapshot && mFrame.valid() && mCoverage &&
        !(mCoverage&~knownCoverage) && compatible(*mSnapshot,mExtent); }
    std::uint32_t coverage() const { return valid()?mCoverage:0; }
    Frame frame() const { return valid()?mFrame:Frame{}; }
    Extent extent() const { return valid()?mExtent:Extent{}; }
    ID3D12Resource* diffuse() const { return valid()?mSnapshot->resource(0):nullptr; }
    ID3D12Resource* specular() const { return valid()?mSnapshot->resource(1):nullptr; }
    ID3D12Resource* normal() const { return valid()?mSnapshot->resource(2):nullptr; }
    ID3D12Resource* emissive() const
        { return valid() && mSnapshot->config().emissive?mSnapshot->resource(3):nullptr; }
    ID3D12Resource* depth() const { return valid()?mSnapshot->depth():nullptr; }
    bool apply(AdmissionInput& admission) const
    {
        if(!valid() || admission.frame!=mFrame.number
            || admission.config.render.width!=mExtent.width
            || admission.config.render.height!=mExtent.height) return false;
        admission.supported|=mCoverage;
        return true;
    }
};

// Move-only frame owner used at the producer/scene boundary.  Invalid adoption
// is transactional: neither the source snapshot nor this owner is modified.
class TerrainSceneFrameOwner
{
    TerrainOutputSnapshot mSnapshot;
    Frame mFrame;
    Extent mExtent;
    std::uint32_t mCoverage=0;
    bool mOwned=false;
public:
    TerrainSceneFrameOwner()=default;
    TerrainSceneFrameOwner(const TerrainSceneFrameOwner&)=delete;
    TerrainSceneFrameOwner& operator=(const TerrainSceneFrameOwner&)=delete;
    TerrainSceneFrameOwner(TerrainSceneFrameOwner&&)=default;
    TerrainSceneFrameOwner& operator=(TerrainSceneFrameOwner&&)=default;

    bool adopt(TerrainOutputSnapshot&& snapshot,Frame frame,Extent extent,
        TerrainSceneInput& output,std::uint32_t coverage=Terrain)
    {
        if(mOwned) return false;
        TerrainSceneInput validation;
        if(!validation.bind(snapshot,frame,extent,coverage)) return false;
        mSnapshot=std::move(snapshot); mFrame=frame; mExtent=extent;
        mCoverage=coverage; mOwned=true;
        return view(output);
    }
    bool view(TerrainSceneInput& output) const
    {
        if(!mOwned) return false;
        TerrainSceneInput candidate;
        if(!candidate.bind(mSnapshot,mFrame,mExtent,mCoverage)) return false;
        output=candidate; return true;
    }
    bool owned() const { return mOwned; }
};
}
