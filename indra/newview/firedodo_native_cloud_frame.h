// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_cloud_renderer.h"
#include "firedodo_native_sky_capture.h"

namespace firedodo_native
{
struct CloudFrameOptions
{
    std::array<float,4> clear={0,0,0,0};
    // Diagnostic GL comparison only. Native live rendering normally leaves this
    // false and renders to an exact-size offscreen target.
    bool alignOpenGLDerivativeQuads=false;
    bool valid() const { for(float v:clear) if(!std::isfinite(v)) return false; return true; }
};
// Owned, immutable-by-convention handoff from main/render-thread capture to an
// offscreen native cloud renderer. No GL calls, replay file, queue or submission.
struct CloudFrameSnapshot
{
    Id frame=0,geometryRevision=0;
    CloudFrameView view;
    SkyTextureSnapshot current,next;
    std::vector<SkyGeometrySource> dome;
    SkyUniformSnapshot uniforms;
};

// Transactional copy. The GL viewport origin is intentionally not propagated:
// this renderer owns an independent zero-origin target, while the captured
// projection already represents the source view. Origin is still range-checked.
inline HRESULT makeCloudFrame(const SkyDomeSample& sample,const std::array<int,4>& viewport,
    const std::vector<SkyGeometrySource>& dome,const CloudFrameOptions& options,CloudFrameSnapshot& output)
{
    output={};
    if(sample.parameters.pass!=SkyDomePass::Clouds || !sample.frame || !sample.geometryRevision ||
        !sample.finite() || !sample.effectiveUniforms || !options.valid() ||
        viewport[0]<-32768 || viewport[0]>32768 || viewport[1]<-32768 || viewport[1]>32768 ||
        viewport[2]<=0 || viewport[2]>4096 || viewport[3]<=0 || viewport[3]>4096 ||
        dome.empty() || dome.size()>CloudGeometryBuffer::maxSegments ||
        !sample.textures[3] || !sample.textures[4]) return E_INVALIDARG;
    CloudConstants packet;
    if(!packCloudConstants(*sample.effectiveUniforms,packet)) return E_INVALIDARG;
    const auto& current=*sample.textures[3]; const auto& next=*sample.textures[4];
    if(current.role!=SkyTextureRole::CloudCurrent || next.role!=SkyTextureRole::CloudNext ||
        current.validate()!=SkyTextureCheck::Ready || next.validate()!=SkyTextureCheck::Ready) return E_INVALIDARG;
    std::size_t vertices=0,indices=0;
    for(const auto& segment:dome) {
        if(segment.kind!=SkyGeometryKind::DomeStrip || segment.validate()!=SkyGeometryResult::Ready) return E_INVALIDARG;
        vertices+=segment.vertices.size(); indices+=segment.indices.size();
        if(vertices>CloudGeometryBuffer::maxVertices || indices>CloudGeometryBuffer::maxIndices) return E_INVALIDARG;
    }
    CloudFrameSnapshot candidate;
    candidate.frame=sample.frame; candidate.geometryRevision=sample.geometryRevision;
    candidate.view.width=static_cast<unsigned>(viewport[2]); candidate.view.height=static_cast<unsigned>(viewport[3]);
    candidate.view.topPadding=options.alignOpenGLDerivativeQuads?(candidate.view.height&1u):0;
    candidate.view.clear=options.clear;
    for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c)
        for(unsigned k=0;k<4;++k)
            candidate.view.transform[r*4+c]+=sample.projection[k*4+r]*sample.modelView[c*4+k];
    if(!candidate.view.valid()) return E_INVALIDARG;
    try {
        candidate.current=current; candidate.next=next; candidate.dome=dome;
        candidate.uniforms=*sample.effectiveUniforms;
    } catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
    output=std::move(candidate); return S_OK;
}
}
