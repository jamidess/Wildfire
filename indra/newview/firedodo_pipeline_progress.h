// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstddef>

// What the viewer's own screens need to know about the shaders and pipelines that are being made.

// Called once by the viewer before its first picture: the login screen is shown while they are being made, and the
// world is shown without ray tracing until ray tracing has its own.
void firedodoBuildPipelinesBehindThePicture() noexcept;

// True while something is left to make. The figures count shaders and pipelines together.
bool firedodoPipelineBuildProgress(std::size_t& outDone, std::size_t& outTotal) noexcept;
