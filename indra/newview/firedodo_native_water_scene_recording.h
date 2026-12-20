// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_frame.h"
#include <d3d12.h>

namespace firedodo_native
{
// Same-list continuation. Optional opaque haze precedes pre-water alpha;
// optical water follows it before the existing water composer. Source
// color/depth enter and leave RT/DEPTH_WRITE. Water outputs
// are allocated before preflight and leave COPY_SOURCE after record. No
// submission/fence/wait is performed here; the scene caller owns retirement.
class WaterSceneRecording
{
public:
    virtual ~WaterSceneRecording()=default;
    virtual bool ready() const=0;
    virtual bool recorded() const=0;
    virtual bool matchesDevice(ID3D12Device* device) const=0;
    virtual Id frame() const=0;
    virtual Extent extent() const=0;
    virtual HRESULT preflight(ID3D12Resource* color,ID3D12Resource* depth) const=0;
    virtual HRESULT recordOpaqueHaze(ID3D12GraphicsCommandList*,ID3D12Resource*,
        ID3D12Resource*,unsigned,unsigned) { return S_OK; }
    virtual HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,
        ID3D12Resource* depth,unsigned width,unsigned height)=0;
    virtual ID3D12Resource* outputColor() const=0;
    virtual ID3D12Resource* outputDepth() const=0;
    // Below-water output alpha is sampled scene glow. Coverage is output1.r
    // and both resources remain COPY_SOURCE until the scene composer reads them.
    virtual ID3D12Resource* outputCoverage() const { return nullptr; }
    virtual bool preservesSceneAlpha() const { return false; }
};
}
