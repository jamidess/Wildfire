// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cstdint>

struct FiredodoFrameGenInputsV2;
struct ID3D12Resource;
struct IDXGISwapChain3;

namespace firedodo_streamline
{
// Probe receipts describe actual SDK submissions while interpolation stays off.
struct FrameGenDeliveryReceipt
{
    IDXGISwapChain3* swapChain = nullptr;
    std::uint32_t token = 0;
    std::uint32_t colorWidth = 0;
    std::uint32_t colorHeight = 0;
    std::array<std::uint32_t, 4> resourceStates{};
    std::array<std::uint32_t, 4> resourceFormats{};
    std::int32_t offResult = -1;
    std::int32_t constantsResult = -1;
    std::int32_t tagsResult = -1;
    std::int32_t clearedTagsResult = -1;
    bool validatedInputs = false;
};

FrameGenDeliveryReceipt* exchangeFrameGenDeliveryReceiptForTest(FrameGenDeliveryReceipt* receipt) noexcept;
bool frameGenDeliveryRequestedForTest() noexcept;
void observeFrameGenDeliveryForTest(IDXGISwapChain3& chain, ID3D12Resource& backBuffer,
                                    const FiredodoFrameGenInputsV2& inputs) noexcept;
}
