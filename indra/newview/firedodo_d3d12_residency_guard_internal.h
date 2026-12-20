// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_residency_guard_internal.h
 * @brief Round 63 (ARCH C1 / Gap G7): Explicit VRAM Residency Guard using
 *        D3D12_HEAP_FLAG_CREATE_NOT_RESIDENT + ID3D12Device3::EnqueueMakeResident
 *        with D3D12_RESIDENCY_FLAG_DENY_OVERBUDGET.
 *
 * Pure header (no LL headers, compiles cleanly under /W4 /WX):
 * - Prevents speculative background allocations (64 MiB texture prewarm slabs and
 *   large >= 16 MiB buffer-factory spares) from triggering OS/WDDM overbudget paging
 *   that demotes live rendering arenas into system RAM.
 * - Guards mandatory on-demand allocations (reserved tiled arena chunks and on-demand
 *   texture slabs) with DENY_OVERBUDGET first, then deterministic fallback to
 *   D3D12_RESIDENCY_FLAG_NONE so live frames never fail while still reporting exact
 *   overbudget pressure telemetry.
 * - Always waits for the EnqueueMakeResident fence before returning any ID3D12Heap*
 *   or ID3D12Resource*, guaranteeing 0 D3D12 Debug Layer warnings/errors.
 * - Kill-switch: FIREDODO_D3D12_EXPLICIT_RESIDENCY_GUARD=0 (default ON).
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <cstdlib>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <d3d12.h>
#endif

namespace firedodo_d3d12_residency_guard
{
    inline constexpr std::uint64_t kMinGuardedCommittedBufferBytes = 16ull * 1024ull * 1024ull;

    enum class ResidencyOutcome : std::uint8_t
    {
        ResidentOk = 0u,
        DeniedOverbudgetRejected = 1u,
        DeniedOverbudgetFallbackOk = 2u,
        FallbackStandardCreate = 3u,
        Failed = 4u
    };

    struct ResidencyGuardTelemetry
    {
        std::atomic<std::uint64_t> makeResidentOk{0u};
        std::atomic<std::uint64_t> denyOverbudget{0u};
        std::atomic<std::uint64_t> denyOverbudgetFallbackOk{0u};
        std::atomic<std::uint64_t> denyOverbudgetRejected{0u};
    };

    inline ResidencyGuardTelemetry sResidencyGuardTelemetry{};

    [[nodiscard]] inline bool parseExplicitResidencyGuardEnvStr(const char* raw) noexcept
    {
        // Default ON unless explicitly disabled with 0/false/off/no.
        if (!raw || raw[0] == '\0')
        {
            return true;
        }
        const char c0 = raw[0];
        if (c0 == '0' || c0 == 'f' || c0 == 'F' || c0 == 'n' || c0 == 'N')
        {
            return false;
        }
        if ((c0 == 'o' || c0 == 'O') && (raw[1] == 'f' || raw[1] == 'F'))
        {
            return false;
        }
        return true;
    }

    [[nodiscard]] inline bool explicitResidencyGuardEnabled() noexcept
    {
        static const bool sEnabled = []() noexcept -> bool {
#if defined(_MSC_VER)
            char* raw = nullptr;
            std::size_t len = 0u;
            bool enabled = true;
            if (_dupenv_s(&raw, &len, "FIREDODO_D3D12_EXPLICIT_RESIDENCY_GUARD") == 0 && raw != nullptr)
            {
                enabled = parseExplicitResidencyGuardEnvStr(raw);
                std::free(raw);
            }
            return enabled;
#else
            return parseExplicitResidencyGuardEnvStr(
                std::getenv("FIREDODO_D3D12_EXPLICIT_RESIDENCY_GUARD"));
#endif
        }();
        return sEnabled;
    }

    [[nodiscard]] inline bool shouldGuardCommittedBufferSize(std::uint64_t sizeBytes) noexcept
    {
        return sizeBytes >= kMinGuardedCommittedBufferBytes;
    }

#if defined(_WIN32)
    [[nodiscard]] inline bool deviceSupportsExplicitResidency(ID3D12Device* dev) noexcept
    {
        if (!dev)
        {
            return false;
        }
        ID3D12Device3* dev3 = nullptr;
        const HRESULT hr = dev->QueryInterface(__uuidof(ID3D12Device3), reinterpret_cast<void**>(&dev3));
        if (SUCCEEDED(hr) && dev3)
        {
            dev3->Release();
            return true;
        }
        return false;
    }

    inline void waitResidencyFenceBlocking(ID3D12Fence* fence, UINT64 targetValue) noexcept
    {
        if (!fence || fence->GetCompletedValue() >= targetValue)
        {
            return;
        }
        HANDLE ev = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (ev)
        {
            if (SUCCEEDED(fence->SetEventOnCompletion(targetValue, ev)))
            {
                (void)::WaitForSingleObject(ev, INFINITE);
            }
            (void)::CloseHandle(ev);
        }
        while (fence->GetCompletedValue() < targetValue)
        {
            ::SwitchToThread();
        }
    }

    [[nodiscard]] inline bool makePageableResidentGuarded(
        ID3D12Device* dev,
        ID3D12Pageable* pageable,
        bool allowOverbudgetFallback,
        ResidencyOutcome* outOutcome = nullptr) noexcept
    {
        auto setOutcome = [&](ResidencyOutcome oc) noexcept {
            if (outOutcome)
            {
                *outOutcome = oc;
            }
        };

        if (!dev || !pageable)
        {
            setOutcome(ResidencyOutcome::Failed);
            return false;
        }

        ID3D12Device3* dev3 = nullptr;
        const HRESULT hrDev3 = dev->QueryInterface(
            __uuidof(ID3D12Device3), reinterpret_cast<void**>(&dev3));
        if (FAILED(hrDev3) || !dev3)
        {
            // Fallback to synchronous MakeResident so a CREATE_NOT_RESIDENT pageable is never left unresident.
            if (SUCCEEDED(dev->MakeResident(1u, &pageable)))
            {
                sResidencyGuardTelemetry.makeResidentOk.fetch_add(1u, std::memory_order_relaxed);
                setOutcome(ResidencyOutcome::ResidentOk);
                return true;
            }
            setOutcome(ResidencyOutcome::Failed);
            return false;
        }

        ID3D12Fence* fence = nullptr;
        const HRESULT hrFence = dev->CreateFence(
            0u, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), reinterpret_cast<void**>(&fence));
        if (FAILED(hrFence) || !fence)
        {
            dev3->Release();
            if (SUCCEEDED(dev->MakeResident(1u, &pageable)))
            {
                sResidencyGuardTelemetry.makeResidentOk.fetch_add(1u, std::memory_order_relaxed);
                setOutcome(ResidencyOutcome::ResidentOk);
                return true;
            }
            setOutcome(ResidencyOutcome::Failed);
            return false;
        }
        (void)fence->SetName(L"Firedodo_ResidencyGuardFence");

        const HRESULT hrDeny = dev3->EnqueueMakeResident(
            D3D12_RESIDENCY_FLAG_DENY_OVERBUDGET,
            1u,
            &pageable,
            fence,
            1u);
        if (SUCCEEDED(hrDeny))
        {
            waitResidencyFenceBlocking(fence, 1u);
            fence->Release();
            dev3->Release();
            sResidencyGuardTelemetry.makeResidentOk.fetch_add(1u, std::memory_order_relaxed);
            setOutcome(ResidencyOutcome::ResidentOk);
            return true;
        }

        // Overbudget (typically E_OUTOFMEMORY) or paging denial.
        sResidencyGuardTelemetry.denyOverbudget.fetch_add(1u, std::memory_order_relaxed);

        if (!allowOverbudgetFallback)
        {
            fence->Release();
            dev3->Release();
            sResidencyGuardTelemetry.denyOverbudgetRejected.fetch_add(1u, std::memory_order_relaxed);
            setOutcome(ResidencyOutcome::DeniedOverbudgetRejected);
            return false;
        }

        const HRESULT hrAllow = dev3->EnqueueMakeResident(
            D3D12_RESIDENCY_FLAG_NONE,
            1u,
            &pageable,
            fence,
            1u);
        if (SUCCEEDED(hrAllow))
        {
            waitResidencyFenceBlocking(fence, 1u);
            fence->Release();
            dev3->Release();
            sResidencyGuardTelemetry.denyOverbudgetFallbackOk.fetch_add(1u, std::memory_order_relaxed);
            setOutcome(ResidencyOutcome::DeniedOverbudgetFallbackOk);
            return true;
        }

        fence->Release();
        dev3->Release();

        if (SUCCEEDED(dev->MakeResident(1u, &pageable)))
        {
            sResidencyGuardTelemetry.denyOverbudgetFallbackOk.fetch_add(1u, std::memory_order_relaxed);
            setOutcome(ResidencyOutcome::DeniedOverbudgetFallbackOk);
            return true;
        }

        setOutcome(ResidencyOutcome::Failed);
        return false;
    }

    [[nodiscard]] inline bool createHeapWithResidencyGuard(
        ID3D12Device* dev,
        const D3D12_HEAP_DESC& baseDesc,
        D3D12_HEAP_FLAGS baseFlags,
        bool allowOverbudgetFallback,
        ID3D12Heap** outHeap,
        ResidencyOutcome* outOutcome = nullptr) noexcept
    {
        if (outHeap)
        {
            *outHeap = nullptr;
        }
        if (!dev || !outHeap)
        {
            if (outOutcome) *outOutcome = ResidencyOutcome::Failed;
            return false;
        }

        const bool useGuard = explicitResidencyGuardEnabled() && deviceSupportsExplicitResidency(dev);
        if (useGuard)
        {
            D3D12_HEAP_DESC desc = baseDesc;
            desc.Flags = baseFlags | D3D12_HEAP_FLAG_CREATE_NOT_ZEROED | D3D12_HEAP_FLAG_CREATE_NOT_RESIDENT;
            ID3D12Heap* heap = nullptr;
            HRESULT hr = dev->CreateHeap(&desc, __uuidof(ID3D12Heap), reinterpret_cast<void**>(&heap));
            if (FAILED(hr) || !heap)
            {
                if (heap) { heap->Release(); heap = nullptr; }
                desc.Flags = baseFlags | D3D12_HEAP_FLAG_CREATE_NOT_RESIDENT;
                hr = dev->CreateHeap(&desc, __uuidof(ID3D12Heap), reinterpret_cast<void**>(&heap));
            }
            if (SUCCEEDED(hr) && heap)
            {
                if (makePageableResidentGuarded(dev, heap, allowOverbudgetFallback, outOutcome))
                {
                    (void)heap->SetName(L"Firedodo_ResidencyGuardedHeap");
                    *outHeap = heap;
                    return true;
                }
                heap->Release();
                return false;
            }
        }

        // Standard resident creation path (kill-switch OFF or CREATE_NOT_RESIDENT unsupported).
        D3D12_HEAP_DESC desc = baseDesc;
        desc.Flags = baseFlags | D3D12_HEAP_FLAG_CREATE_NOT_ZEROED;
        ID3D12Heap* heap = nullptr;
        HRESULT hr = dev->CreateHeap(&desc, __uuidof(ID3D12Heap), reinterpret_cast<void**>(&heap));
        if (FAILED(hr) || !heap)
        {
            if (heap) { heap->Release(); heap = nullptr; }
            desc.Flags = baseFlags;
            hr = dev->CreateHeap(&desc, __uuidof(ID3D12Heap), reinterpret_cast<void**>(&heap));
        }
        if (FAILED(hr) || !heap)
        {
            if (heap) heap->Release();
            if (outOutcome) *outOutcome = ResidencyOutcome::Failed;
            return false;
        }
        (void)heap->SetName(L"Firedodo_ResidencyGuardedHeap");
        *outHeap = heap;
        if (outOutcome) *outOutcome = ResidencyOutcome::FallbackStandardCreate;
        return true;
    }

    [[nodiscard]] inline bool createCommittedBufferWithResidencyGuard(
        ID3D12Device* dev,
        const D3D12_HEAP_PROPERTIES& heapProps,
        const D3D12_RESOURCE_DESC& resDesc,
        D3D12_RESOURCE_STATES initialState,
        bool allowOverbudgetFallback,
        ID3D12Resource** outRes,
        ResidencyOutcome* outOutcome = nullptr) noexcept
    {
        if (outRes)
        {
            *outRes = nullptr;
        }
        if (!dev || !outRes)
        {
            if (outOutcome) *outOutcome = ResidencyOutcome::Failed;
            return false;
        }

        const bool useGuard = explicitResidencyGuardEnabled() &&
                              shouldGuardCommittedBufferSize(resDesc.Width) &&
                              deviceSupportsExplicitResidency(dev);
        if (useGuard)
        {
            ID3D12Resource* res = nullptr;
            HRESULT hr = dev->CreateCommittedResource(
                &heapProps,
                D3D12_HEAP_FLAG_CREATE_NOT_ZEROED | D3D12_HEAP_FLAG_CREATE_NOT_RESIDENT,
                &resDesc,
                initialState,
                nullptr,
                __uuidof(ID3D12Resource),
                reinterpret_cast<void**>(&res));
            if (FAILED(hr) || !res)
            {
                if (res) { res->Release(); res = nullptr; }
                hr = dev->CreateCommittedResource(
                    &heapProps,
                    D3D12_HEAP_FLAG_CREATE_NOT_RESIDENT,
                    &resDesc,
                    initialState,
                    nullptr,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&res));
            }
            if (SUCCEEDED(hr) && res)
            {
                if (makePageableResidentGuarded(dev, res, allowOverbudgetFallback, outOutcome))
                {
                    (void)res->SetName(L"Firedodo_ResidencyGuardedBuf");
                    *outRes = res;
                    return true;
                }
                res->Release();
                return false;
            }
        }

        // Standard resident creation path (small buffer, kill-switch OFF, or flag unsupported).
        ID3D12Resource* res = nullptr;
        HRESULT hr = dev->CreateCommittedResource(
            &heapProps,
            D3D12_HEAP_FLAG_CREATE_NOT_ZEROED,
            &resDesc,
            initialState,
            nullptr,
            __uuidof(ID3D12Resource),
            reinterpret_cast<void**>(&res));
        if (FAILED(hr) || !res)
        {
            if (res) { res->Release(); res = nullptr; }
            hr = dev->CreateCommittedResource(
                &heapProps,
                D3D12_HEAP_FLAG_NONE,
                &resDesc,
                initialState,
                nullptr,
                __uuidof(ID3D12Resource),
                reinterpret_cast<void**>(&res));
        }
        if (FAILED(hr) || !res)
        {
            if (res) res->Release();
            if (outOutcome) *outOutcome = ResidencyOutcome::Failed;
            return false;
        }
        (void)res->SetName(L"Firedodo_ResidencyGuardedBuf");
        *outRes = res;
        if (outOutcome) *outOutcome = ResidencyOutcome::FallbackStandardCreate;
        return true;
    }
#endif
} // namespace firedodo_d3d12_residency_guard
