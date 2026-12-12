#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <d3d12.h>
#include <wrl/client.h>

struct FiredodoFrameGenInputsV2;
struct ID3D12CommandQueue;
struct ID3D12Resource;
struct IDXGISwapChain3;

namespace firedodo_streamline
{
using CreateFactory = HRESULT (WINAPI*)(REFIID, void**);

struct Hooks
{
    PFN_D3D12_CREATE_DEVICE createDevice = nullptr;
    CreateFactory createFactory = nullptr;
};

bool initialize() noexcept;
bool supportsAdapter(LUID luid) noexcept;
Hooks interposerHooks() noexcept;
bool registerDevice(ID3D12Device& device) noexcept;

struct ReflexLatency
{
    std::uint32_t gpuActiveRenderTimeUs = 0;
    std::uint64_t pcLatencyUs = 0;
};

bool bindReflexSwapChain(IDXGISwapChain3& chain) noexcept;
void unbindReflexSwapChain() noexcept;
bool applyReflexMode(int mode) noexcept;
void beginReflexFrame() noexcept;
void markReflex(int marker) noexcept;
void discardReflexFrame() noexcept;
bool readReflexLatency(ReflexLatency& latency) noexcept;

struct LiveFrameGenTelemetry
{
    bool runtimeReady = false;
    bool active = false;
    std::uint64_t presentedFrames = 0u;
    std::uint64_t generatedFrames = 0u;
    const char* reason = "";
};

bool isLiveFrameGenSupported() noexcept;
bool isLiveFrameGenActive() noexcept;
void queryLiveFrameGenTelemetry(LiveFrameGenTelemetry& out) noexcept;
void disableLiveFrameGen(bool freeResources) noexcept;
bool prepareLiveFrameGenPresent(
    IDXGISwapChain3& chain,
    ID3D12CommandQueue& queue,
    ID3D12Resource& backBuffer,
    const FiredodoFrameGenInputsV2& inputs,
    bool enabled) noexcept;
void finishLiveFrameGenPresent(IDXGISwapChain3& chain, HRESULT presentHr) noexcept;

struct ReflexCallReceipt
{
    IDXGISwapChain3* boundSwapChain = nullptr;
    std::uint32_t requestedToken = 0;
    std::uint32_t issuedToken = 0;
    std::int32_t tokenResult = -1;
    std::int32_t sleepResult = -1;
    std::array<std::int32_t, 6> markerResults{-1, -1, -1, -1, -1, -1};
    std::array<std::uint32_t, 6> markerCalls{};
    std::array<std::int32_t, 6> markerOrder{-1, -1, -1, -1, -1, -1};
    std::size_t markerCount = 0;
};

struct ReflexFrameReport
{
    std::uint64_t frame = 0;
    std::array<std::uint64_t, 6> markerTimes{};
    std::uint64_t gpuRenderEnd = 0;
};

struct ReflexStateReceipt
{
    std::int32_t result = -1;
    bool lowLatencyAvailable = false;
    bool latencyReportAvailable = false;
    std::array<ReflexFrameReport, 64> reports{};
};

// Diagnostics keep these results on the invoking render thread.
ReflexCallReceipt* exchangeReflexCallReceiptForTest(ReflexCallReceipt* receipt) noexcept;
ReflexStateReceipt readReflexStateForTest() noexcept;

// Keep the module alive across Release calls on any of its COM proxies.
void stop() noexcept;
void unload() noexcept;

[[nodiscard]] IUnknown* acquireNativeReference(IUnknown* source) noexcept;

// The normal backend borrows its input. Streamline's native result is owned
// and queried for the exact interface before it is exposed to another SDK.
template<class Interface>
struct NativeInterface
{
    Interface* source = nullptr;
    Microsoft::WRL::ComPtr<Interface> reference;

    Interface* get() const noexcept
    {
        return reference ? reference.Get() : source;
    }
};

template<class Interface>
[[nodiscard]] NativeInterface<Interface> nativeInterface(Interface* source) noexcept
{
    NativeInterface<Interface> result;
    result.source = source;
    Microsoft::WRL::ComPtr<IUnknown> native;
    native.Attach(acquireNativeReference(source));
    if (native)
    {
        (void)native.As(&result.reference);
    }
    return result;
}
}
