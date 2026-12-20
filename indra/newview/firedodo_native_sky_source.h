// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU mirror at buffer construction, not a certificate of a visible draw.
#pragma once
#include "firedodo_native_sky_geometry.h"
namespace firedodo_native
{
struct SkyGeometrySource
{
    SkyGeometryKind kind=SkyGeometryKind::DomeStrip;
    std::vector<SkyVertex> vertices;
    std::vector<std::uint32_t> indices;
    SkyGeometryResult validate() const { return SkyGeometry::validate(kind,vertices,indices); }
    SkyGeometryResult snapshot(SkyGeometryIdentity identity,SkyGeometry& output) const
    {
        return output.capture(identity,kind,vertices,indices);
    }
};
// Copy only the range consumed by complete GL_TRIANGLES primitives, not unused
// buffer capacity. Readers are CPU-strider adapters; never invoke GL here.
template<class VertexReader> SkyGeometryResult copySkyStars(SkyGeometrySource& out,
    unsigned allocated,unsigned requested,VertexReader read)
{
    out={}; out.kind=SkyGeometryKind::Stars;
    if(requested>allocated) return SkyGeometryResult::InvalidData;
    const unsigned complete=requested-requested%3;
    if(complete>SkyGeometry::maxVertices) return SkyGeometryResult::Limit;
    out.vertices.resize(complete);
    for(unsigned i=0;i<complete;++i) out.vertices[i]=read(i);
    const auto result=out.validate();
    if(result!=SkyGeometryResult::Ready) out={};
    return result;
}
template<class VertexReader,class IndexReader> SkyGeometryResult copySkyDome(SkyGeometrySource& out,
    unsigned vertexCount,unsigned indexCount,VertexReader readVertex,IndexReader readIndex)
{
    out={};
    if(vertexCount>SkyGeometry::maxVertices || indexCount>SkyGeometry::maxIndices) return SkyGeometryResult::Limit;
    out.vertices.resize(vertexCount); out.indices.resize(indexCount);
    for(unsigned i=0;i<vertexCount;++i) out.vertices[i]=readVertex(i);
    for(unsigned i=0;i<indexCount;++i) out.indices[i]=readIndex(i);
    const auto result=out.validate();
    if(result!=SkyGeometryResult::Ready) out={};
    return result;
}
}
