// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_capture.h"
#include "firedodo_native_sky_star_renderer.h"

namespace firedodo_native
{
// Owned, immutable-by-convention handoff from the exact main-view GL star draw
// to the isolated D3D12 renderer. It contains no GL handles or borrowed data.
struct SkyStarFrameSnapshot
{
    SkyStarState state;
    SkyGeometry geometry;
    SkyTextureSnapshot bloom;

    SkyStarDrawInput drawInput() const { return {state,&geometry,&bloom}; }
};

inline SkyClipTransform transposeSkyStarMatrix(const std::array<float,16>& columnMajor)
{
    SkyClipTransform output;
    for(unsigned row=0;row<4;++row)
        for(unsigned column=0;column<4;++column)
            output.values[row*4+column]=columnMajor[column*4+row];
    return output;
}

inline HRESULT makeSkyStarFrame(const SkyStarSample& sample,
    const std::array<int,4>& viewport,SkyStarFrameSnapshot& output)
{
    output={};
    if(!sample.complete() || viewport[0]<-32768 || viewport[0]>32768 ||
        viewport[1]<-32768 || viewport[1]>32768 || viewport[2]<=0 || viewport[2]>4096 ||
        viewport[3]<=0 || viewport[3]>4096) return E_INVALIDARG;

    SkyStarFrameSnapshot candidate;
    const SkyGeometryIdentity identity={sample.frame,1,sample.geometryRevision,sample.geometryRevision};
    try
    {
        candidate.bloom=*sample.bloom;
        const auto captured=sample.geometry.snapshot(identity,candidate.geometry);
        if(captured!=SkyGeometryResult::Ready) return E_INVALIDARG;
    }
    catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }

    candidate.state.identity=identity;
    candidate.state.clip=SkyClipTransform::fromOpenGL(sample.clipGL);
    candidate.state.texture=transposeSkyStarMatrix(sample.textureGL);
    candidate.state.viewport={static_cast<unsigned>(viewport[2]),static_cast<unsigned>(viewport[3])};
    candidate.state.blendFactor=sample.blendFactor;
    candidate.state.sourceAlpha=sample.sourceAlpha;
    candidate.state.customAlpha=sample.customAlpha;
    candidate.state.time=sample.time;
    candidate.state.bloomResource=candidate.bloom.resource;
    candidate.state.bloomRevision=candidate.bloom.revision;
    candidate.state.mainView=sample.mainView;
    candidate.state.hdri=sample.hdri;
    candidate.state.reflection=sample.reflection;
    candidate.state.shaderReady=sample.shaderReady;
    candidate.state.bloomReady=true;
    if(!candidate.drawInput().valid()) return E_INVALIDARG;
    output=std::move(candidate);
    return S_OK;
}
}
