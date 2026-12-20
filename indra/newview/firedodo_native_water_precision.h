// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstdint>

namespace firedodo_native
{
enum class WaterColorPrecision { Unspecified, UNorm8, Float16, Float32 };

// Sized, linear RGBA attachment formats only. No guesses for sRGB, packed or
// unsized formats: those need separate encoding/rounding controls.
inline WaterColorPrecision waterColorPrecisionFromGL(std::uint32_t format)
{
    switch(format) {
    case 0x8058: return WaterColorPrecision::UNorm8;  // GL_RGBA8
    case 0x881a: return WaterColorPrecision::Float16; // GL_RGBA16F
    case 0x8814: return WaterColorPrecision::Float32; // GL_RGBA32F
    default: return WaterColorPrecision::Unspecified;
    }
}
inline bool validWaterColorPrecision(WaterColorPrecision precision)
{
    return static_cast<unsigned>(precision)<=static_cast<unsigned>(WaterColorPrecision::Float32);
}
}
