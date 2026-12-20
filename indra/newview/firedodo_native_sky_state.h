// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_geometry.h"
namespace firedodo_native
{
// Row-major storage, column-vector multiplication: clip = M * float4(position,1).
// Final D3D clip convention: z in [0,w]. No implicit transpose, jitter or Y flip.
struct SkyClipTransform
{
    std::array<float,16> values={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    bool finite() const
    {
        for(float n:values) if(!std::isfinite(n)) return false;
        return true;
    }
    // Only for standard OpenGL [-w,w] clip depth, not zero-to-one clip control.
    static SkyClipTransform fromOpenGL(const std::array<float,16>& columnMajor)
    {
        SkyClipTransform out;
        for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c)
            out.values[r*4+c]=columnMajor[c*4+r];
        for(unsigned c=0;c<4;++c) out.values[8+c]=.5f*out.values[8+c]+.5f*out.values[12+c];
        return out;
    }
};
enum class SkyDepth { Disabled, ReadLessEqual };
enum class SkyBlend { Opaque, SourceOver, AlphaAdd };
enum class SkyCull { None, Back };
// One main-view draw's selected state. Does NOT capture atmosphere, textures,
// previous-frame deformation, jitter or reflection/probe policy.
struct SkyDrawState
{
    SkyGeometryIdentity identity;
    SkyClipTransform clip;
    Extent viewport;
    SkyDepth depth=SkyDepth::Disabled;
    SkyBlend blend=SkyBlend::Opaque;
    SkyCull cull=SkyCull::None;
    bool validFor(const SkyGeometry& geometry) const
    {
        return geometry.readyFor(identity.frame,identity.epoch,identity.resource,identity.revision)
            && viewport.valid() && clip.finite()
            && (depth==SkyDepth::Disabled || depth==SkyDepth::ReadLessEqual)
            && (blend==SkyBlend::Opaque || blend==SkyBlend::SourceOver || blend==SkyBlend::AlphaAdd)
            && (cull==SkyCull::None || cull==SkyCull::Back);
    }
    // The first diagnostic PSO supports this subset only; no silent fallback.
    bool diagnosticRasterSupported() const
    {
        return depth==SkyDepth::Disabled && blend==SkyBlend::Opaque && cull==SkyCull::None;
    }
};
}
