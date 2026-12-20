// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include <d3d12.h>

namespace firedodo_native
{
// Borrowed, frame-bound postprocessing owner. The scene queue retains no
// resources here; its caller holds the owner through final consumer retirement.
// Source color enters/leaves RENDER_TARGET and depth enters/leaves DEPTH_WRITE.
class ScenePostRecording
{
public:
    virtual ~ScenePostRecording()=default;
    virtual bool ready() const=0;
    virtual bool recorded() const=0;
    virtual bool matchesDevice(ID3D12Device*) const=0;
    virtual Id frame() const=0;
    virtual Extent extent() const=0;
    virtual HRESULT record(ID3D12GraphicsCommandList*,ID3D12Resource*,ID3D12Resource*,
        std::uint32_t,std::uint32_t)=0;
};
}
