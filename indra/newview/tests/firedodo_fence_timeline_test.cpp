// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual registry only. Pointer tags are canonical identities, never COM objects.
#include "../firedodo_native_fence_timeline.h"
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

namespace
{
namespace registry = firedodo_native::fence_timeline_detail;
using registry::FenceBinding;
using registry::bindFence;
constexpr auto invalid = firedodo_native::completionInvalidValue;
unsigned checks = 0, failures = 0;
alignas(16) std::array<std::uint64_t, 128> pointerTags{};
IUnknown* tag(std::size_t index) noexcept
{ return reinterpret_cast<IUnknown*>(&pointerTags[index]); }
void require(bool value, const char* name)
{ ++checks; if (!value) { ++failures; std::fprintf(stderr, "ASSERT:%s\n", name); } }
std::size_t occupied() noexcept
{
    std::size_t result = 0;
    for (auto& slot : registry::fenceOwners) if (slot.load(std::memory_order_seq_cst)) ++result;
    return result;
}
std::size_t matches(IUnknown* identity) noexcept
{
    std::size_t result = 0;
    for (auto& slot : registry::fenceOwners) if (slot.load(std::memory_order_seq_cst) == identity) ++result;
    return result;
}
bool empty(const FenceBinding& value) noexcept
{ return value.slot == FenceBinding::none && value.identity == 0; }

void ownershipAndMoves()
{
    require(occupied() == 0, "fresh-process-registry-empty");
    FenceBinding a, b, rejected;
    require(bindFence(nullptr, rejected) == E_INVALIDARG && empty(rejected), "null-identity-rejected");
    require(bindFence(tag(0), a) == S_OK && !empty(a), "first-canonical-identity-bound");
    require(bindFence(tag(1), b) == S_OK && !empty(b), "second-canonical-identity-bound");
    const auto first = a.identity, second = b.identity;
    require(first >= (std::uint64_t(1) << 63) && second > first && second != invalid,
        "distinct-fences-mint-distinct-identities");
    require(bindFence(tag(0), rejected) == E_INVALIDARG && empty(rejected), "duplicate-physical-fence-rejected");
    const auto oldSlot = a.slot;
    require(bindFence(tag(2), a) == E_INVALIDARG && a.slot == oldSlot && a.identity == first,
        "occupied-output-is-transactional");
    FenceBinding moved(std::move(a));
    require(empty(a) && moved.identity == first && matches(tag(0)) == 1, "move-constructor-transfers-only-owner");
    require(bindFence(tag(0), rejected) == E_INVALIDARG && empty(rejected), "moved-binding-retains-exclusivity");
    b = std::move(moved);
    require(empty(moved) && b.identity == first && matches(tag(1)) == 0 && matches(tag(0)) == 1,
        "move-assignment-releases-destination-slot");
    FenceBinding c, d;
    require(bindFence(tag(1), c) == S_OK && c.identity > second, "rebound-destination-has-new-identity");
    b.reset();
    require(empty(b) && matches(tag(0)) == 0, "reset-releases-physical-slot");
    require(bindFence(tag(0), d) == S_OK && d.identity > first, "close-and-rebind-never-recycles-id");
    c.reset(); d.reset();
    require(occupied() == 0, "all-moved-owners-explicitly-released");
}

void capacityAndRollback()
{
    std::array<FenceBinding, 64> live;
    for (std::size_t i = 0; i < live.size(); ++i)
        require(bindFence(tag(i), live[i]) == S_OK && live[i].slot < 64, "bounded-slot-admission");
    require(occupied() == 64, "all-64-slots-accounted");
    FenceBinding full, replacement, duplicate;
    const auto before = registry::nextIdentity.load(std::memory_order_relaxed);
    require(bindFence(tag(90), full) == E_OUTOFMEMORY && empty(full), "full-registry-rejects-clean-output");
    require(registry::nextIdentity.load(std::memory_order_relaxed) == before, "capacity-failure-does-not-consume-id");
    live[17].reset();
    require(occupied() == 63 && matches(tag(17)) == 0, "release-creates-one-physical-hole");
    require(bindFence(tag(90), replacement) == S_OK && replacement.identity >= before,
        "hole-reuse-mints-new-identity");
    require(bindFence(tag(90), duplicate) == E_INVALIDARG && empty(duplicate), "hole-reuse-still-deduplicates");
    for (auto& value : live) value.reset();
    replacement.reset();
    require(occupied() == 0, "capacity-test-releases-all-slots");
}

void destructorRelease()
{
    std::uint64_t previous = 0;
    {
        FenceBinding value;
        require(bindFence(tag(5), value) == S_OK, "scoped-binding-created");
        previous = value.identity;
    }
    require(matches(tag(5)) == 0 && occupied() == 0, "destructor-releases-slot");
    FenceBinding again;
    require(bindFence(tag(5), again) == S_OK && again.identity > previous, "destructor-rebind-keeps-monotonic-id");
    again.reset();
    require(occupied() == 0, "destructor-case-empty");
}

struct StartGate
{
    std::mutex mutex;
    std::condition_variable changed;
    unsigned arrived = 0;
    bool go = false;
    void enter()
    {
        std::unique_lock<std::mutex> lock(mutex);
        ++arrived; changed.notify_all();
        changed.wait(lock, [this] { return go; });
    }
    void release()
    {
        std::unique_lock<std::mutex> lock(mutex);
        changed.wait(lock, [this] { return arrived == 8; });
        go = true; changed.notify_all();
    }
};
void simultaneousClaims()
{
    std::set<std::uint64_t> identities;
    for (unsigned round = 0; round < 32; ++round)
    {
        std::array<FenceBinding, 4> background;
        for (std::size_t i = 0; i < background.size(); ++i)
            require(bindFence(tag(100 + i), background[i]) == S_OK, "race-background-created");
        background[0].reset(); background[2].reset();
        require(occupied() == 2, "race-starts-with-live-slots-and-holes");
        // Bindings are MAIN-owned and remain alive through every join and check.
        std::array<FenceBinding, 8> bindings;
        std::array<HRESULT, 8> results{};
        std::array<std::thread, 8> threads;
        StartGate start;
        IUnknown* identity = tag(64 + round % 16);
        for (std::size_t i = 0; i < threads.size(); ++i)
            threads[i] = std::thread([&, i] { start.enter(); results[i] = bindFence(identity, bindings[i]); });
        start.release();
        for (auto& thread : threads) thread.join();
        unsigned winners = 0;
        for (auto result : results) if (result == S_OK) ++winners;
        require(winners <= 1, "concurrent-at-most-one-live-writer");
        for (std::size_t i = 0; i < bindings.size(); ++i)
            require(results[i] == S_OK ? !empty(bindings[i]) && identities.insert(bindings[i].identity).second :
                results[i] == E_INVALIDARG && empty(bindings[i]), "concurrent-results-and-unique-ids");
        // Both contenders may reject; retry must succeed once no owner won.
        FenceBinding retry;
        const auto retried = bindFence(identity, retry);
        require(winners == 0 ? retried == S_OK : retried == E_INVALIDARG, "race-failure-rollback-allows-retry");
        require(retried != S_OK || identities.insert(retry.identity).second, "retry-id-never-recycled");
        require(matches(identity) == 1, "one-binding-remains-through-race-observation");
        for (auto& binding : bindings) binding.reset();
        retry.reset(); for (auto& binding : background) binding.reset();
        require(occupied() == 0, "race-cleanup-releases-every-slot");
    }
    require(identities.size() == 32, "one-unique-final-owner-per-race-round");
}

struct SimulatedOwner
{
    FenceBinding binding;
    bool poisoned = false;
    HRESULT close() noexcept { if (poisoned) return E_FAIL; binding.reset(); return S_OK; }
};
// Intentionally one bounded CPU-only quarantine, kept through process exit.
SimulatedOwner* quarantined = nullptr;
void poisonRetention()
{
    auto owner = std::make_unique<SimulatedOwner>();
    require(bindFence(tag(120), owner->binding) == S_OK, "simulated-owner-created");
    owner->poisoned = true;
    require(owner->close() == E_FAIL && matches(tag(120)) == 1, "poisoned-owner-does-not-unbind");
    quarantined = owner.release();
    FenceBinding duplicate;
    require(quarantined && bindFence(tag(120), duplicate) == E_INVALIDARG && empty(duplicate),
        "quarantined-owner-retains-physical-exclusivity");
    require(occupied() == 1, "only-quarantined-cpu-owner-retained");
}

void saturationLast()
{
    const auto before = registry::nextIdentity.load(std::memory_order_relaxed);
    require(before < invalid - 1, "counter-fault-injection-only-advances");
    // Controlled CPU-process fault injection only, LAST. Never reset backwards.
    registry::nextIdentity.store(invalid - 1, std::memory_order_relaxed);
    FenceBinding last, overflow;
    require(bindFence(tag(121), last) == S_OK && last.identity == invalid - 1, "last-valid-high-domain-id");
    const auto slots = occupied();
    require(bindFence(tag(122), overflow) == HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW) && empty(overflow),
        "saturated-counter-rejects-bind-without-output");
    require(occupied() == slots && matches(tag(122)) == 0, "identity-failure-rolls-back-claimed-slot");
    require(registry::reserveIdentity() == 0 && registry::reserveIdentity() == 0 &&
        registry::nextIdentity.load(std::memory_order_relaxed) == invalid, "saturation-is-terminal-not-wraparound");
    last.reset();
    require(occupied() == 1 && matches(tag(121)) == 0, "saturation-cleanup-preserves-only-quarantine");
}
}

int main()
{
    ownershipAndMoves(); capacityAndRollback(); destructorRelease(); simultaneousClaims();
    poisonRetention(); saturationLast();
    std::printf("{\"checks\":%u,\"failures\":%u,\"race_rounds\":32,\"threads_per_round\":8}\n", checks, failures);
    return failures ? 1 : 0;
}
