// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Owned, CPU-only geometry for one sky draw. No GL objects or native submission.
#pragma once
#include "firedodo_native_frame.h"
#include <vector>
#include <utility>

namespace firedodo_native
{
enum class SkyGeometryKind { DomeStrip, Stars };
enum class SkyGeometryResult { Ready, Unavailable, InvalidIdentity, Unsupported, Limit, InvalidData };
struct SkyVertex
{
    float position[3]={};
    float uv[2]={};
    float color[4]={1,1,1,1};
};
struct SkyGeometryIdentity
{
    Id frame=0,epoch=0,resource=0,revision=0;
};
// Producer packs the selected draw into zero-based vertices/indices; no base
// vertex or implicit range. Dome strips retain degenerate connectors and winding.
// Primitive restart is not supported. Each dome segment is a separate packet.
class SkyGeometry
{
public:
    SkyGeometry()=default;
    SkyGeometry(const SkyGeometry&)=default;
    SkyGeometry& operator=(const SkyGeometry& other)
    {
        if(this!=&other) { SkyGeometry copy(other); *this=std::move(copy); }
        return *this;
    }
    SkyGeometry(SkyGeometry&& other) noexcept { *this=std::move(other); }
    SkyGeometry& operator=(SkyGeometry&& other) noexcept
    {
        if(this!=&other) {
            mReady=std::exchange(other.mReady,false);
            mIdentity=other.mIdentity; other.mIdentity={}; mKind=other.mKind;
            mVertices=std::move(other.mVertices); mIndices=std::move(other.mIndices);
        }
        return *this;
    }
    static constexpr std::size_t maxVertices=65536,maxIndices=262144;
    static SkyGeometryResult validate(SkyGeometryKind kind,const std::vector<SkyVertex>& vertices,
        const std::vector<std::uint32_t>& indices,bool primitiveRestart=false)
    {
        if(primitiveRestart || (kind!=SkyGeometryKind::DomeStrip && kind!=SkyGeometryKind::Stars))
            return SkyGeometryResult::Unsupported;
        if(vertices.size()>maxVertices || indices.size()>maxIndices) return SkyGeometryResult::Limit;
        if(vertices.empty()) return indices.empty() ? SkyGeometryResult::Unavailable : SkyGeometryResult::InvalidData;
        if(kind==SkyGeometryKind::DomeStrip) {
            if(indices.size()<3) return SkyGeometryResult::InvalidData;
        } else if(!indices.empty() || vertices.size()%3!=0) return SkyGeometryResult::InvalidData;
        for(const auto index:indices) if(index>=vertices.size()) return SkyGeometryResult::InvalidData;
        for(const auto& v:vertices) {
            for(float n:v.position) if(!std::isfinite(n)) return SkyGeometryResult::InvalidData;
            for(float n:v.uv) if(!std::isfinite(n)) return SkyGeometryResult::InvalidData;
            for(float n:v.color) if(!std::isfinite(n)) return SkyGeometryResult::InvalidData;
        }
        return SkyGeometryResult::Ready;
    }
    SkyGeometryResult capture(SkyGeometryIdentity identity,SkyGeometryKind kind,
        const std::vector<SkyVertex>& vertices,const std::vector<std::uint32_t>& indices,
        bool primitiveRestart=false)
    {
        // A failed capture cannot leave an earlier frame usable.
        const bool aliases=&vertices==&mVertices || &indices==&mIndices;
        mReady=false; mIdentity={}; mVertices.clear(); mIndices.clear();
        if(aliases) return SkyGeometryResult::Unsupported;
        if(!identity.frame || !identity.epoch || !identity.resource || !identity.revision)
            return SkyGeometryResult::InvalidIdentity;
        const auto valid=validate(kind,vertices,indices,primitiveRestart);
        if(valid!=SkyGeometryResult::Ready) return valid;
        // Finish both allocations before publishing readiness (also on exception).
        std::vector<SkyVertex> ownedVertices(vertices);
        std::vector<std::uint32_t> ownedIndices(indices);
        mVertices=std::move(ownedVertices); mIndices=std::move(ownedIndices);
        mIdentity=identity; mKind=kind; mReady=true;
        return SkyGeometryResult::Ready;
    }
    bool readyFor(Id frame,Id epoch,Id resource,Id revision) const
    {
        return mReady && !mVertices.empty() && mIdentity.frame==frame && mIdentity.epoch==epoch
            && mIdentity.resource==resource && mIdentity.revision==revision;
    }
    SkyGeometryKind kind() const { return mKind; }
    const std::vector<SkyVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
private:
    bool mReady=false;
    SkyGeometryIdentity mIdentity;
    SkyGeometryKind mKind=SkyGeometryKind::DomeStrip;
    std::vector<SkyVertex> mVertices;
    std::vector<std::uint32_t> mIndices;
};
}
