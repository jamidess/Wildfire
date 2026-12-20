// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstdint>

class LLGLTFPreviewTexture;

namespace firedodo_z2_material_geometry
{
struct Probe
{
    const LLGLTFPreviewTexture* target = nullptr;
    std::uint32_t ownedDraws = 0;
    std::uint32_t legacyDraws = 0;
    std::uint32_t legacyColorWrites = 0;
    std::uint32_t indices = 0;
    std::uint64_t rangeDigest = 14695981039346656037ULL;
    std::uint64_t vboSerial = 0;
    std::uint32_t vboEpoch = 0;
    bool fallback = false;
};

Probe* exchangeProbeForTest(Probe* probe) noexcept;
}
