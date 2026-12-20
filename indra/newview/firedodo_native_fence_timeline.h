// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Canonical physical-fence ownership shared by native COPY components.
// Registration only: no wait, COM call, heap list or static destructor here.
#pragma once
#include "firedodo_native_completion.h"
#include <d3d12.h>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace firedodo_native
{
namespace fence_timeline_detail
{
// One high identity domain for texture/geometry owners and physical timelines.
// IDs never recycle, including after a successful close. Header-inline state is
// shared within one executable/module; independent DLL copies are unsupported.
// Callers must not invent identities from this domain.
inline std::atomic<std::uint64_t> nextIdentity{std::uint64_t(1) << 63};
inline std::uint64_t reserveIdentity() noexcept
{
    auto value = nextIdentity.load(std::memory_order_relaxed);
    while (value && value != completionInvalidValue)
        if (nextIdentity.compare_exchange_weak(value, value + 1,
            std::memory_order_relaxed, std::memory_order_relaxed)) return value;
    return 0;
}

// No mutex, wait, heap list, COM call, or static destructor in the registry.
// Each occupied slot borrows a canonical IUnknown held strongly by its State.
// Poison/forgotten-close quarantine keeps that State AND its slot alive.
inline std::array<std::atomic<IUnknown*>, 64> fenceOwners{};
struct FenceBinding
{
    static constexpr std::size_t none = 64;
    std::size_t slot = none;
    std::uint64_t identity = 0;
    FenceBinding() = default;
    FenceBinding(const FenceBinding&) = delete;
    FenceBinding& operator=(const FenceBinding&) = delete;
    FenceBinding(FenceBinding&& other) noexcept
        : slot(std::exchange(other.slot, none)), identity(std::exchange(other.identity, 0)) {}
    FenceBinding& operator=(FenceBinding&& other) noexcept
    {
        if (this != &other) { reset(); slot = std::exchange(other.slot, none); identity = std::exchange(other.identity, 0); }
        return *this;
    }
    ~FenceBinding() { reset(); }
    void reset() noexcept
    {
        if (slot != none) fenceOwners[slot].store(nullptr, std::memory_order_seq_cst);
        slot = none; identity = 0;
    }
};

inline HRESULT bindFence(IUnknown* fence, FenceBinding& output) noexcept
{
    if (!fence || output.slot != FenceBinding::none) return E_INVALIDARG;
    for (auto& old : fenceOwners)
        if (old.load(std::memory_order_seq_cst) == fence) return E_INVALIDARG;
    for (std::size_t i = 0; i < fenceOwners.size(); ++i)
    {
        IUnknown* empty = nullptr;
        if (!fenceOwners[i].compare_exchange_strong(empty, fence,
            std::memory_order_seq_cst, std::memory_order_seq_cst)) continue;
        // The seq_cst claim/scan order spans every slot, including reused
        // holes: a later claimant sees an earlier still-live binding. Both
        // contenders may reject; two live bindings may never be accepted.
        for (std::size_t j = 0; j < fenceOwners.size(); ++j)
            if (j != i && fenceOwners[j].load(std::memory_order_seq_cst) == fence)
            { fenceOwners[i].store(nullptr, std::memory_order_seq_cst); return E_INVALIDARG; }
        const auto identity = reserveIdentity();
        if (!identity)
        { fenceOwners[i].store(nullptr, std::memory_order_seq_cst); return HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW); }
        output.slot = i; output.identity = identity; return S_OK;
    }
    return E_OUTOFMEMORY;
}
}
}
