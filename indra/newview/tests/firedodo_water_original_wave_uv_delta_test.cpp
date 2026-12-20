// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Production-default headers first: the candidate is a runtime selector,
// not an alternate renderer/class definition hidden behind a test macro.
#define NOMINMAX
#include <utility>
#include "../firedodo_native_water_renderer.h"
#define FIREDODO_WATER_FRAGMENT_UV_COMPACT_TEST
#define FIREDODO_WATER_WAVE_UV_IDENTITY_TEST
#define FIREDODO_WATER_WAVE_UV_DELTA_TEST
#define FIREDODO_WATER_WAVE_UV_LIVE_FRAME_TEST
#include "firedodo_water_original_wave_uv_test.cpp"
