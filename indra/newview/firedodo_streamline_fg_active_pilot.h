// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_streamline_framegen_delivery.h"

#include <cstdint>
#include <d3d12.h>

namespace firedodo_streamline
{
// Available only through explicit fixture calls. Public viewer settings never arm it.
struct FrameGenPilotQualification
{
    std::int32_t offResult = -1;
    std::int32_t stateResult = -1;
    std::uint32_t status = 0;
    std::uint32_t minDimension = 0;
    std::uint32_t maxGenerated = 0;
    std::uint32_t rawPresented = 0;
    bool runtimeVersionMatch = false;
    bool proxyMatchesQueue = false;
    bool adapterMatches = false;
};

struct FrameGenPilotFrame
{
    FrameGenDeliveryReceipt delivery;
    std::uint64_t worldSerial = 0;
    std::uint64_t worldFence = 0;
    std::uint64_t queueFenceValue = 0;
    std::uint64_t queueFenceCompleted = 0;
    std::uint64_t sdkFenceValue = 0;
    std::uint32_t sdkStatus = 0;
    std::uint32_t sdkPresented = 0;
    std::uint32_t sdkApiErrors = 0;
    std::int32_t sdkLastApiError = 0;
    std::int32_t onResult = -1;
    std::int32_t stateResult = -1;
    std::int32_t presentResult = -1;
    std::int32_t queueSignalResult = -1;
    bool sdkFenceExposed = false;
    bool allowActivation = false;
    bool activated = false;
    bool queueCompleted = false;
    bool canContinue = false;
};

void rememberFrameGenPilotProxyQueueForTest(IDXGISwapChain3& chain, ID3D12CommandQueue& queue) noexcept;
bool queryFrameGenPilotOffForTest(IDXGISwapChain3& chain, ID3D12CommandQueue& queue, LUID expected,
                                 FrameGenPilotQualification& result) noexcept;
FrameGenPilotFrame* exchangeFrameGenPilotFrameForTest(FrameGenPilotFrame* frame) noexcept;
bool frameGenPilotRequestedForTest() noexcept;
bool frameGenPilotCanRenderForTest() noexcept;
bool frameGenPilotCanChangeSwapChainForTest() noexcept;
bool prepareFrameGenPilotPresentForTest(IDXGISwapChain3& chain, ID3D12CommandQueue& queue,
                                      ID3D12Resource& backBuffer, const FiredodoFrameGenInputsV2& inputs,
                                      std::uint64_t serial, std::uint64_t fence) noexcept;
bool frameGenPilotPresentStartAcceptedForTest() noexcept;
bool finishFrameGenPilotPresentForTest(IDXGISwapChain3& chain, ID3D12CommandQueue& queue, HRESULT present) noexcept;
bool stopFrameGenPilotForTest(std::int32_t& offResult, std::int32_t& freeResult) noexcept;
}

// Require the serial from the same call that actually rendered this exact swapchain
// backbuffer. The cutover and Streamline proxy must use the exact same direct queue.
std::uint64_t firedodoFrameGenPilotWorldFenceForTest(ID3D12CommandQueue& queue, std::uint64_t serial) noexcept;
