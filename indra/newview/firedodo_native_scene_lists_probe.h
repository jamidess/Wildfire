#pragma once

#include <cstdint>

struct ID3D12CommandQueue;
struct ID3D12Fence;
struct ID3D12GraphicsCommandList;

// An isolated fixture may record queries on the actual scene lists. The
// recording thread calls opened/closing outside worker ownership of the lists.
struct FiredodoNativeSceneListsProbe
{
    void (*opened)(void*, ID3D12GraphicsCommandList*) noexcept = nullptr;
    void (*closing)(void*, ID3D12GraphicsCommandList*) noexcept = nullptr;
    void (*submitted)(void*, ID3D12CommandQueue*, ID3D12Fence*, std::uint64_t sceneSerial,
                      std::uint64_t fenceValue, ID3D12GraphicsCommandList* const*, std::uint32_t count) noexcept = nullptr;
    void* context = nullptr;
};

FiredodoNativeSceneListsProbe firedodoExchangeNativeSceneListsProbeForTest(
    const FiredodoNativeSceneListsProbe& probe) noexcept;
