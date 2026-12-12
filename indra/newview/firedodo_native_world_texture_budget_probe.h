#pragma once

#include <cstdint>

// Fixture-local upper bound on the policy's computed resident-world budget.
// A zero limit restores the ordinary policy. DXGI accounting is untouched.
std::uint64_t firedodoExchangeNativeWorldTextureBudgetCapForTest(std::uint64_t bytes) noexcept;
