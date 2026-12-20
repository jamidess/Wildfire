// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace firedodo_bridge
{
// Optional render targets may be released when their effect is disabled.
// isComplete() also accepts depth-only targets, so test the requested attachment.
// Always bind the fallback explicitly: skipping a bind leaves stale sampler data.
template<class TextureUnit, class RenderTarget, class FallbackTexture>
void bindOptionalRenderTarget(TextureUnit& unit, RenderTarget& target,
                              const FallbackTexture& fallback, bool depth = false)
{
    if (depth ? target.getDepth() != 0 : target.getNumTextures() != 0)
    {
        unit.bind(&target, depth);
    }
    else
    {
        unit.bindFast(fallback);
    }
}
}
