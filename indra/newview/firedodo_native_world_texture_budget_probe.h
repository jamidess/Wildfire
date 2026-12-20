// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstdint>

// Fixture-local upper bound on the policy's computed resident-world budget.
// A zero limit restores the ordinary policy. DXGI accounting is untouched.
std::uint64_t firedodoExchangeNativeWorldTextureBudgetCapForTest(std::uint64_t bytes) noexcept;
