// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <utility>
// Load the production-default compact implementation BEFORE test macros.
// This exercises the viewer's source selection, not just an opt-in variant.
#include "../firedodo_native_water_renderer.h"
#define FIREDODO_WATER_FRAGMENT_UV_COMPACT_TEST
#define FIREDODO_WATER_WAVE_UV_LIVE_FRAME_TEST
#include "firedodo_water_original_wave_uv_test.cpp"
