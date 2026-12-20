// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include <d3d12.h>
#include <cstddef>

namespace firedodo_native
{
// Borrowed by the scene queue; the caller retains all owned GPU inputs until
// that queue's fence retires. Forward shader families share the same targets.
class AlphaSceneRecording
{
public:
    virtual ~AlphaSceneRecording()=default;
    virtual bool ready() const=0;
    virtual bool recorded() const=0;
    virtual bool matchesDevice(ID3D12Device*) const=0;
    virtual Id frame() const=0;
    virtual Extent extent() const=0;
    virtual std::size_t drawCount() const=0;
    virtual std::size_t fullbrightCount() const=0;
    virtual HRESULT record(ID3D12GraphicsCommandList*,ID3D12Resource*,ID3D12Resource*,
        std::uint32_t,std::uint32_t)=0;
    virtual HRESULT recordRange(ID3D12GraphicsCommandList*,ID3D12Resource*,ID3D12Resource*,
        std::uint32_t,std::uint32_t,std::size_t,std::size_t)=0;
};

enum class AlphaShaderFamily { Simple,LegacyMaterial,PbrMaterial,Glow };
struct AlphaSceneRun
{
    AlphaShaderFamily family=AlphaShaderFamily::Simple;
    std::size_t first=0,count=0;
};
}
