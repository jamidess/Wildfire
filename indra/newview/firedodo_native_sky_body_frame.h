// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_capture.h"

namespace firedodo_native
{
// Deep-owned, immutable-by-convention handoff from one exact main-view body
// draw. An absent body (most commonly a textureless atmospheric sun) is not a
// snapshot and is intentionally represented by an empty optional at admission.
struct SkyBodyFrameSnapshot
{
    SkyBodyState state;
    SkyBodyGeometry geometry;
    SkyTextureSnapshot current;
    std::optional<SkyTextureSnapshot> next;

    SkyBodyDrawInput drawInput() const
        { return {state,&geometry,&current,next?&*next:nullptr}; }
};

inline SkyClipTransform transposeSkyBodyMatrix(const std::array<float,16>& columnMajor)
{
    SkyClipTransform output;
    for(unsigned row=0;row<4;++row)
        for(unsigned column=0;column<4;++column)
            output.values[row*4+column]=columnMajor[column*4+row];
    return output;
}

inline HRESULT makeSkyBodyFrame(const SkyBodySample& sample,const std::array<int,4>& viewport,
    SkyBodyFrameSnapshot& output)
{
    output={};
    if(!sample.complete() || viewport[0]<-32768 || viewport[0]>32768 ||
        viewport[1]<-32768 || viewport[1]>32768 || viewport[2]<=0 || viewport[2]>4096 ||
        viewport[3]<=0 || viewport[3]>4096) return E_INVALIDARG;

    SkyBodyFrameSnapshot candidate;
    const SkyGeometryIdentity identity={sample.frame,1,sample.geometryRevision,sample.geometryRevision};
    try
    {
        candidate.current=*sample.current;
        if(sample.next) candidate.next=*sample.next;
        if(!captureSkyBodyGeometry(sample.geometry,identity,candidate.geometry)) return E_INVALIDARG;
    }
    catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }

    candidate.state.identity=identity; candidate.state.kind=sample.geometry.kind;
    candidate.state.clip=SkyClipTransform::fromOpenGL(sample.clipGL);
    candidate.state.texture=transposeSkyBodyMatrix(sample.textureGL);
    candidate.state.viewport={static_cast<unsigned>(viewport[2]),static_cast<unsigned>(viewport[3])};
    candidate.state.moonDirection=sample.moonDirection;
    candidate.state.blendFactor=sample.blendFactor; candidate.state.moonBrightness=sample.moonBrightness;
    candidate.state.currentResource=candidate.current.resource;
    candidate.state.currentRevision=candidate.current.revision;
    candidate.state.currentReady=true;
    if(candidate.next) {
        candidate.state.nextResource=candidate.next->resource;
        candidate.state.nextRevision=candidate.next->revision; candidate.state.nextReady=true;
    }
    candidate.state.mainView=sample.mainView; candidate.state.hdri=sample.hdri;
    candidate.state.reflection=sample.reflection; candidate.state.shaderReady=sample.shaderReady;
    candidate.state.draw=sample.draw;
    if(!candidate.drawInput().valid()) return E_INVALIDARG;
    output=std::move(candidate); return S_OK;
}

inline HRESULT makeOptionalSkyBodyFrame(const SkyBodySample* sample,const std::array<int,4>& viewport,
    std::optional<SkyBodyFrameSnapshot>& output)
{
    output.reset();
    if(!sample) return S_FALSE;
    SkyBodyFrameSnapshot candidate;
    const HRESULT hr=makeSkyBodyFrame(*sample,viewport,candidate);
    if(FAILED(hr)) return hr;
    output=std::move(candidate); return S_OK;
}
}
