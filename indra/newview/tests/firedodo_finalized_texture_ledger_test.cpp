// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual atomic allocation ledger/RAII helper. No Device or completed GPU token.
#include "../firedodo_native_finalized_texture.h"
#include <array>
#include <condition_variable>
#include <cstdio>
#include <limits>
#include <mutex>
#include <thread>
#include <type_traits>
#include <vector>

namespace
{
using namespace firedodo_native;
using namespace firedodo_native::finalized_texture_detail;
constexpr auto invalid = completionInvalidValue;
unsigned checks = 0, failures = 0;
void require(bool value, const char* label)
{
    ++checks;
    if (!value) { ++failures; std::fprintf(stderr, "ASSERT:%s\n", label); }
}
struct Group { const char* name; unsigned checks; };
std::vector<Group> groups;
template<class F> void group(const char* name, F function)
{
    const auto before = checks; function(); groups.push_back({name, checks-before});
}
struct Gate
{
    std::mutex mutex;
    std::condition_variable changed;
    unsigned arrived = 0;
    bool open = false;
    void enter()
    {
        std::unique_lock<std::mutex> lock(mutex);
        ++arrived; changed.notify_all();
        changed.wait(lock, [this] { return open; });
    }
    void await(unsigned count)
    {
        std::unique_lock<std::mutex> lock(mutex);
        changed.wait(lock, [this,count] { return arrived == count; });
    }
    void release()
    {
        std::lock_guard<std::mutex> lock(mutex); open = true; changed.notify_all();
    }
};
struct Probe
{
    std::weak_ptr<BudgetLedger> ledger;
    Gate* destructionGate = nullptr;
    std::atomic<unsigned> releases{0};
    std::atomic<bool> ledgerAlive{false};
    std::atomic<std::uint64_t> bytesDuringRelease{0};
    std::atomic<std::uint32_t> outputsDuringRelease{0};
};
struct ObservedResource
{
    std::shared_ptr<Probe> probe;
    ~ObservedResource()
    {
        if (!probe) return;
        const auto ledger = probe->ledger.lock();
        probe->ledgerAlive.store(bool(ledger));
        if (ledger)
        {
            const auto s = ledger->snapshot();
            probe->bytesDuringRelease.store(s.residentBytes);
            probe->outputsDuringRelease.store(s.liveOutputs);
        }
        if (probe->destructionGate) probe->destructionGate->enter();
        probe->releases.fetch_add(1);
    }
};
using Owner = ChargedResource<ObservedResource>;
static_assert(!std::is_copy_constructible<BudgetCharge>::value, "charge cannot duplicate accounting");
static_assert(std::is_nothrow_move_constructible<BudgetCharge>::value, "charge moves without throwing");
static_assert(!std::is_move_constructible<Owner>::value, "real charged owner has stable lifetime");
static_assert(!std::is_constructible<NativeFinalizedTexture,NativeFinalizedTextureInfo>::value,
    "public metadata cannot mint completed texture");
static_assert(!std::is_constructible<NativeFinalizedTexture,ID3D12Resource*>::value,
    "raw resource cannot mint completed texture");
static_assert(!std::is_constructible<NativeFinalizedTexture,std::shared_ptr<void>>::value,
    "untyped owner cannot mint completed texture");
static_assert(!std::is_aggregate<NativeFinalizedTexture>::value, "opaque token is not an aggregate");

std::shared_ptr<Owner> owner(const std::shared_ptr<BudgetLedger>& ledger,
    std::uint64_t bytes, const std::shared_ptr<Probe>& probe)
{
    auto result = std::make_shared<Owner>();
    require(result->charge.acquire(ledger, bytes) == S_OK, "owned-resource-charge-acquired");
    result->resource.probe = probe; return result;
}

void invalidArguments()
{
    for (const auto bytes : {std::uint64_t(0), invalid})
    {
        auto ledger = std::make_shared<BudgetLedger>(bytes, 2);
        require(!ledger->valid() && ledger->reserve(1) == E_INVALIDARG, "invalid-ledger-byte-limit");
        require(ledger->snapshot().residentBytes == 0 && ledger->snapshot().liveOutputs == 0,
            "invalid-ledger-does-not-charge");
    }
    BudgetLedger noOutputs(128, 0);
    require(!noOutputs.valid() && noOutputs.reserve(1) == E_INVALIDARG, "zero-output-limit-invalid");
    auto ledger = std::make_shared<BudgetLedger>(128, 2);
    require(ledger->valid(), "valid-ledger-configuration");
    for (const auto bytes : {std::uint64_t(0), invalid})
        require(ledger->reserve(bytes) == E_INVALIDARG, "invalid-reservation-size");
    BudgetCharge empty;
    require(empty.acquire({}, 1) == E_INVALIDARG && !empty.valid() && empty.bytes() == 0,
        "null-ledger-charge-rejected");
    const auto tooLarge = ledger->reserve(129);
    require(tooLarge == E_OUTOFMEMORY, "oversize-permanent-rejection");
    require(ledger->snapshot().residentBytes <= 128, "byte-budget-never-exceeded");
    if (tooLarge == S_OK) ledger->release(129); // Keep private broken-policy mutants safe.
    require(ledger->snapshot().residentBytes == 0 && ledger->snapshot().liveOutputs == 0,
        "failed-reservation-does-not-leak-count");
}

void oldNewPeakAndRollback()
{
    auto ledger = std::make_shared<BudgetLedger>(192, 3);
    BudgetCharge old, next, temporary;
    require(old.acquire(ledger, 64) == S_OK, "old-version-reserved");
    require(next.acquire(ledger, 128) == S_OK, "new-version-admitted-with-old-still-live");
    auto s = ledger->snapshot();
    require(s.residentBytes == 192 && s.liveOutputs == 2 && s.peakBytes == 192,
        "old-plus-new-full-allocation-peak");
    const auto rejected = temporary.acquire(ledger, 1);
    require(rejected == S_FALSE && !temporary.valid(), "temporary-byte-pressure-is-backpressure");
    s = ledger->snapshot();
    require(s.residentBytes == 192 && s.liveOutputs == 2, "byte-failure-rolls-back-count-reservation");
    require(s.residentBytes <= ledger->maxBytes && s.liveOutputs <= ledger->maxOutputs,
        "both-budget-counters-bounded");
    temporary.reset(); next.reset(); s = ledger->snapshot();
    require(s.residentBytes == 64 && s.liveOutputs == 1 && old.valid(), "rollback-keeps-old-version-charge");
    old.reset(); s = ledger->snapshot();
    require(s.residentBytes == 0 && s.liveOutputs == 0 && s.peakBytes == 192,
        "peak-persists-after-last-reservation-release");
}

void countCapacity()
{
    auto ledger = std::make_shared<BudgetLedger>(1024, 2);
    BudgetCharge first, second, rejected;
    require(first.acquire(ledger, 1) == S_OK && second.acquire(ledger, 1) == S_OK,
        "two-live-output-reservations");
    require(rejected.acquire(ledger, 1) == S_FALSE && !rejected.valid(), "output-count-pressure-is-backpressure");
    require(ledger->snapshot().residentBytes == 2 && ledger->snapshot().liveOutputs == 2,
        "count-pressure-does-not-change-bytes");
    first.reset();
    require(rejected.acquire(ledger, 1) == S_OK && ledger->snapshot().liveOutputs == 2,
        "released-output-slot-can-be-reserved-again");
    second.reset(); rejected.reset();
    require(ledger->snapshot().liveOutputs == 0 && ledger->snapshot().residentBytes == 0,
        "all-count-charges-released");
}

void chargeMoves()
{
    auto ledger = std::make_shared<BudgetLedger>(192, 3);
    BudgetCharge first, other;
    require(first.acquire(ledger, 64) == S_OK && other.acquire(ledger, 32) == S_OK, "move-fixture-reserved");
    require(first.acquire(ledger, 1) == E_UNEXPECTED && first.bytes() == 64,
        "live-charge-reacquire-is-transactional");
    BudgetCharge moved(std::move(first));
    require(!first.valid() && first.bytes() == 0 && moved.valid() && moved.bytes() == 64,
        "move-constructor-transfers-only-charge");
    require(ledger->snapshot().residentBytes == 96 && ledger->snapshot().liveOutputs == 2,
        "moving-does-not-duplicate-budget");
    other = std::move(moved);
    require(!moved.valid() && other.bytes() == 64 && ledger->snapshot().residentBytes == 64 &&
        ledger->snapshot().liveOutputs == 1, "move-assignment-releases-old-destination-once");
    auto& self = other; other = std::move(self);
    require(other.valid() && other.bytes() == 64, "self-move-does-not-release-charge");
    first.reset(); moved.reset(); other.reset(); other.reset();
    require(ledger->snapshot().residentBytes == 0 && ledger->snapshot().liveOutputs == 0,
        "moved-from-and-duplicate-reset-idempotent");
}

void sharedOwnerLifetime()
{
    auto ledger = std::make_shared<BudgetLedger>(128, 1);
    std::weak_ptr<BudgetLedger> weak = ledger;
    auto probe = std::make_shared<Probe>(); probe->ledger = ledger;
    auto resource = owner(ledger, 128, probe);
    std::array<std::shared_ptr<Owner>, 8> aliases;
    for (auto& alias : aliases) alias = resource;
    resource.reset(); ledger.reset();
    require(!weak.expired() && probe->releases.load() == 0, "copied-owners-retain-ledger-and-resource");
    for (std::size_t i = 0; i + 1 < aliases.size(); ++i) aliases[i].reset();
    require(probe->releases.load() == 0 && !weak.expired(), "nonfinal-tokenlike-copy-release-keeps-charge");
    aliases.back().reset();
    require(probe->releases.load() == 1, "last-owner-releases-resource-once");
    require(probe->ledgerAlive.load() && probe->bytesDuringRelease.load() == 128 &&
        probe->outputsDuringRelease.load() == 1, "charge-survives-through-physical-resource-destruction");
    require(weak.expired(), "ledger-dies-only-after-last-physical-owner-and-charge");
}

void blockedPhysicalRelease()
{
    auto ledger = std::make_shared<BudgetLedger>(128, 1);
    Gate destroying;
    auto probe = std::make_shared<Probe>(); probe->ledger = ledger; probe->destructionGate = &destroying;
    auto resource = owner(ledger, 128, probe);
    std::thread last([resource=std::move(resource)]() mutable { resource.reset(); });
    destroying.await(1);
    BudgetCharge candidate;
    const auto whileDestroying = candidate.acquire(ledger, 128);
    require(whileDestroying == S_FALSE && !candidate.valid(), "budget-blocked-until-physical-release-finishes");
    require(probe->bytesDuringRelease.load() == 128 && probe->outputsDuringRelease.load() == 1,
        "worker-physical-destructor-observes-live-charge");
    destroying.release(); last.join();
    candidate.reset();
    require(probe->releases.load() == 1 && ledger->snapshot().residentBytes == 0 &&
        ledger->snapshot().liveOutputs == 0, "cross-thread-last-release-completes-accounting");
    require(candidate.acquire(ledger, 128) == S_OK, "budget-reusable-after-physical-destruction");
    candidate.reset();
}

void oneProducerReleaseRaces()
{
    for (unsigned round = 0; round < 24; ++round)
    {
        auto ledger = std::make_shared<BudgetLedger>(64, 8);
        Gate start;
        std::array<std::shared_ptr<Probe>, 4> probes;
        std::array<std::thread, 4> workers;
        for (std::size_t i = 0; i < workers.size(); ++i)
        {
            probes[i] = std::make_shared<Probe>(); probes[i]->ledger = ledger;
            auto resource = owner(ledger, 8, probes[i]);
            workers[i] = std::thread([&start,resource=std::move(resource)]() mutable { start.enter(); resource.reset(); });
        }
        start.await(4);
        require(ledger->snapshot().residentBytes == 32 && ledger->snapshot().liveOutputs == 4,
            "race-starts-with-four-real-charged-owners");
        start.release();
        for (unsigned attempt = 0; attempt < 16; ++attempt)
        {
            // Only this MAIN thread reserves; workers perform last-reference release.
            BudgetCharge candidate; const auto hr = candidate.acquire(ledger, 24);
            require(hr == S_OK || hr == S_FALSE, "one-producer-race-has-only-admission-or-pressure");
            const auto s = ledger->snapshot();
            require(s.residentBytes <= 64 && s.liveOutputs <= 8 && s.peakBytes <= 64,
                "release-race-never-exceeds-independent-budget-bounds");
            candidate.reset();
        }
        for (auto& worker : workers) worker.join();
        unsigned releases = 0; for (const auto& probe : probes) releases += probe->releases.load();
        require(releases == 4 && ledger->snapshot().residentBytes == 0 && ledger->snapshot().liveOutputs == 0,
            "all-racing-last-references-release-once");
        BudgetCharge after;
        require(after.acquire(ledger, 64) == S_OK, "full-budget-restored-after-joined-releases");
        after.reset();
    }
}

void saturationBoundaries()
{
    BudgetLedger ledger(invalid-1, 8);
    const auto first = ledger.reserve(invalid-2), second = ledger.reserve(1);
    require(first == S_OK && second == S_OK, "near-max-byte-sum-without-overflow");
    require(ledger.snapshot().residentBytes == invalid-1 && ledger.snapshot().liveOutputs == 2,
        "near-max-resident-is-exact");
    const auto one = ledger.reserve(1);
    require(one == S_FALSE, "byte-sentinel-cannot-become-valid-residency");
    if (one == S_OK) ledger.release(1);
    const auto two = ledger.reserve(2);
    require(two == S_FALSE, "unsigned-addition-wraparound-rejected");
    if (two == S_OK) ledger.release(2);
    require(ledger.snapshot().residentBytes == invalid-1 && ledger.snapshot().peakBytes <= invalid-1,
        "failed-near-max-attempts-preserve-residency");
    if (second == S_OK) ledger.release(1);
    if (first == S_OK) ledger.release(invalid-2);
    require(ledger.snapshot().residentBytes == 0 && ledger.snapshot().liveOutputs == 0,
        "near-max-charges-release-without-underflow");
    BudgetLedger count(8, (std::numeric_limits<std::uint32_t>::max)());
    // CPU-only saturation injection; this ledger has no resources/charges.
    count.liveOutputs.store((std::numeric_limits<std::uint32_t>::max)()-1);
    const auto last = count.reserve(1);
    require(last == S_OK && count.snapshot().liveOutputs == (std::numeric_limits<std::uint32_t>::max)(),
        "last-output-counter-value-does-not-wrap");
    require(count.reserve(1) == S_FALSE && count.snapshot().residentBytes == 1,
        "saturated-output-counter-rejects-before-addition");
    if (last == S_OK) count.release(1);
    require(count.snapshot().liveOutputs == (std::numeric_limits<std::uint32_t>::max)()-1,
        "saturation-fixture-does-not-reset-counter-backwards");
}

void opaqueMetadata()
{
    NativeTextureFinalizePlan plan;
    require(plan.valid(), "only-supported-conversion-default");
    for (unsigned value : {0u, 2u, 99u})
    { plan.conversion = static_cast<NativeTextureConversion>(value); require(!plan.valid(), "unknown-conversion-rejected"); }
    NativeTextureFinalizeTicket good{7,11,13,17,19};
    require(good.valid(), "valid-ticket-metadata-is-not-a-completed-token");
    auto invalidEpoch = good; invalidEpoch.deviceEpoch = 0;
    require(!invalidEpoch.valid(), "ticket-device-epoch-zero-rejected");
    invalidEpoch.deviceEpoch = invalid;
    require(!invalidEpoch.valid(), "ticket-device-epoch-sentinel-rejected");
    for (auto member : {&NativeTextureFinalizeTicket::owner, &NativeTextureFinalizeTicket::serial})
        for (const auto value : {std::uint64_t(0), invalid})
        { auto bad = good; bad.*member = value; require(!bad.valid(), "invalid-owner-or-serial-rejected"); }
    for (auto member : {&NativeTextureFinalizeTicket::resource, &NativeTextureFinalizeTicket::revision})
    { auto bad = good; bad.*member = 0; require(!bad.valid(), "zero-resource-or-revision-rejected"); }
    NativeFinalizedTexture empty, copy = empty;
    require(!empty.valid() && !copy.valid() && !empty.resource() && !copy.resource(),
        "default-and-copy-are-not-completed-gpu-tokens");
    require(!empty.matchesDevice(nullptr) && !empty.samePublication(copy), "empty-token-has-no-device-or-publication");
    require(empty.info().width == 0 && empty.info().completion.value == 0 && empty.srv().Format == DXGI_FORMAT_UNKNOWN,
        "empty-token-exposes-no-ready-resource-metadata");
    empty.reset(); copy.reset();
    require(!empty.valid() && !copy.valid(), "empty-token-reset-idempotent");
}
}

int main()
{
    group("invalid-arguments", invalidArguments);
    group("old-new-rollback", oldNewPeakAndRollback);
    group("output-capacity", countCapacity);
    group("charge-moves", chargeMoves);
    group("shared-owner-lifetime", sharedOwnerLifetime);
    group("blocked-physical-release", blockedPhysicalRelease);
    group("one-producer-release-races", oneProducerReleaseRaces);
    group("saturation-boundaries", saturationBoundaries);
    group("opaque-metadata", opaqueMetadata);
    std::printf("{\"checks\":%u,\"failures\":%u,\"completed_gpu_tokens_constructed\":0,\"device_calls\":0,\"groups\":[", checks, failures);
    for (std::size_t i = 0; i < groups.size(); ++i)
        std::printf("%s{\"name\":\"%s\",\"checks\":%u}", i ? "," : "", groups[i].name, groups[i].checks);
    std::printf("]}\n"); return failures ? 1 : 0;
}
