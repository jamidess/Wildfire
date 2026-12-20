// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_haze_renderer.h"
#include "firedodo_native_sky_capture.h"

namespace firedodo_native
{
struct SkyHazeFrameOptions
{
    std::array<float,4> clear={0,0,0,0};
    bool alignOpenGLDerivativeQuads=false;
    bool valid() const { for(float value:clear) if(!std::isfinite(value)) return false; return true; }
};

// Owned, immutable-by-convention handoff from one main-view non-HDRI haze draw
// to the isolated D3D12 renderer. It contains no GL handles or borrowed memory.
struct SkyHazeFrameSnapshot
{
    Id frame=0,geometryRevision=0;
    CloudFrameView view;
    SkyTextureSnapshot rainbow,halo;
    std::vector<SkyGeometrySource> dome;
    SkyUniformSnapshot uniforms;
};

inline HRESULT makeSkyHazeFrame(const SkyDomeSample& sample,const std::array<int,4>& viewport,
    const std::vector<SkyGeometrySource>& dome,const SkyHazeFrameOptions& options,
    SkyHazeFrameSnapshot& output)
{
    output={};
    if(sample.parameters.pass!=SkyDomePass::Haze || !sample.frame || !sample.geometryRevision ||
        !sample.finite() || !sample.effectiveUniforms || !options.valid() ||
        viewport[0]<-32768 || viewport[0]>32768 || viewport[1]<-32768 || viewport[1]>32768 ||
        viewport[2]<=0 || viewport[2]>4096 || viewport[3]<=0 || viewport[3]>4096 ||
        dome.empty() || dome.size()>CloudGeometryBuffer::maxSegments ||
        !sample.textures[1] || !sample.textures[2]) return E_INVALIDARG;
    SkyHazeConstants packet;
    if(!packSkyHazeConstants(*sample.effectiveUniforms,packet)) return E_INVALIDARG;
    const auto& rainbow=*sample.textures[1]; const auto& halo=*sample.textures[2];
    if(rainbow.role!=SkyTextureRole::Rainbow || halo.role!=SkyTextureRole::Halo ||
        rainbow.validate()!=SkyTextureCheck::Ready || halo.validate()!=SkyTextureCheck::Ready) return E_INVALIDARG;
    std::size_t vertices=0,indices=0;
    for(const auto& segment:dome) {
        if(segment.kind!=SkyGeometryKind::DomeStrip || segment.validate()!=SkyGeometryResult::Ready) return E_INVALIDARG;
        vertices+=segment.vertices.size(); indices+=segment.indices.size();
        if(vertices>CloudGeometryBuffer::maxVertices || indices>CloudGeometryBuffer::maxIndices) return E_INVALIDARG;
    }
    SkyHazeFrameSnapshot candidate;
    candidate.frame=sample.frame; candidate.geometryRevision=sample.geometryRevision;
    candidate.view.width=static_cast<unsigned>(viewport[2]);
    candidate.view.height=static_cast<unsigned>(viewport[3]);
    candidate.view.topPadding=options.alignOpenGLDerivativeQuads?(candidate.view.height&1u):0;
    candidate.view.clear=options.clear;
    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
        for(unsigned k=0;k<4;++k)
            candidate.view.transform[row*4+column]+=
                sample.projection[k*4+row]*sample.modelView[column*4+k];
    if(!candidate.view.valid()) return E_INVALIDARG;
    try {
        candidate.rainbow=rainbow; candidate.halo=halo; candidate.dome=dome;
        candidate.uniforms=*sample.effectiveUniforms;
    } catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
    output=std::move(candidate); return S_OK;
}
}
