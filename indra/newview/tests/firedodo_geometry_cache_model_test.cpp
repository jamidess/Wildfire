// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Independent bookkeeping model of the portable policy; no graphics or test hooks.
#include "../firedodo_native_geometry_cache_policy.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <vector>

namespace
{
using namespace firedodo_native;
using Check = GeometryCachePolicyCheck;
std::uint64_t checks = 0, failures = 0, steps = 0;
void need(bool condition, const char* label)
{
    ++checks;
    if (!condition)
    {
        if (failures < 64) std::fprintf(stderr, "FAIL: %s\n", label);
        ++failures;
    }
}
struct Random
{
    std::uint64_t value;
    std::uint64_t next() noexcept
    {
        value ^= value << 13; value ^= value >> 7; value ^= value << 17; return value;
    }
    std::size_t pick(std::size_t count) noexcept
    { return count ? static_cast<std::size_t>(next() % count) : 0; }
};
struct Entry { GeometryCacheHandle handle; bool live; };

// Logical identities and independent outstanding loans are the model's authority.
// Lowest-free slot allocation and all subsequent accounting are predicted by
// this model. Even a corrupted output cannot change the model's action schedule.
struct Model
{
    GeometryCachePolicy actual;
    GeometryCachePolicyLimits limits;
    const std::uint64_t owner, epoch;
    std::map<std::uint64_t, Entry> identities;
    std::map<std::uint64_t, GeometryCpuReservation> loans;
    std::vector<GeometryCacheHandle> handles;
    std::vector<GeometryCpuReservation> oldLoans;
    std::array<std::uint64_t, 32> generations{}, physical{};
    std::uint64_t serial = 0, peak = 0, uploads = 0;
    std::array<std::uint64_t, 18> outcomes{};

    Model(std::uint64_t id, GeometryCachePolicyLimits capacity) :
        limits(capacity), owner((1ull << 42) + id), epoch((1ull << 44) + id)
    { need(actual.create(owner, epoch, limits) == Check::Ready, "model: independent owner creation"); }
    std::uint64_t bytes() const
    {
        std::uint64_t result = 0;
        for (const auto& loan : loans) result += loan.second.bytes;
        return result;
    }
    const Entry* occupant(std::size_t slot) const
    {
        for (const auto& identity : identities) if (identity.second.handle.slot == slot) return &identity.second;
        return nullptr;
    }
    Check status(GeometryCacheHandle handle) const
    {
        if (handle.owner != owner) return Check::OwnerMismatch;
        if (handle.deviceEpoch != epoch) return Check::StaleEpoch;
        if (handle.generation != generations[handle.slot]) return Check::StaleHandle;
        const auto* entry = occupant(handle.slot);
        return entry && entry->live ? Check::Ready : Check::Removed;
    }
    void result(Check observed, Check expected, const char* label)
    { ++outcomes[static_cast<std::size_t>(expected)]; need(observed == expected, label); }
    void verify()
    {
        const auto summary = actual.stats();
        const auto live = static_cast<std::size_t>(std::count_if(identities.begin(), identities.end(),
            [](const auto& item) { return item.second.live; }));
        need(summary.liveSlots == live && summary.retiringSlots == identities.size() - live &&
            summary.freeSlots == limits.maxEntries - identities.size() && summary.exhaustedSlots == 0,
            "model: slot conservation independent of policy counters");
        need(summary.cpuBytes == bytes() && summary.cpuSnapshots == loans.size() &&
            summary.peakCpuBytes == peak && summary.physicalUploadsIssued == uploads,
            "model: complete reservation and upload accounting");
        need(bytes() <= limits.maxCpuBytes && loans.size() <= limits.maxCpuSnapshots,
            "model: hard bounds never exceeded");
        for (std::size_t slot = 0; slot < limits.maxEntries; ++slot)
        {
            const auto observed = actual.slot(slot); const auto* entry = occupant(slot);
            const auto state = !entry ? GeometryCacheSlotState::Free : entry->live ?
                GeometryCacheSlotState::Live : GeometryCacheSlotState::Retiring;
            need(observed.state == state && observed.generation == generations[slot] &&
                observed.physicalRevision == physical[slot], "model: slot state and monotonic counters");
            std::uint64_t slotBytes = 0; std::size_t snapshots = 0;
            for (const auto& loan : loans) if (loan.second.handle.slot == slot)
            { slotBytes += loan.second.bytes; ++snapshots; }
            need(observed.cpuBytes == slotBytes && observed.cpuSnapshots == snapshots,
                "model: no old or new reservation released early");
            std::uint64_t logicalResource = 0;
            for (const auto& identity : identities) if (identity.second.handle.slot == slot) logicalResource = identity.first;
            need(entry ? observed.handle == entry->handle && observed.resource == logicalResource :
                !observed.handle.valid() && observed.resource == 0,
                "model: only live or retiring generations retain identity");
        }
        for (const auto& identity : identities)
        {
            GeometryCacheHandle found;
            result(actual.lookupResource(identity.first, found), identity.second.live ? Check::Ready : Check::Removed,
                "model: logical lookup and removal intent");
            need(identity.second.live ? found == identity.second.handle : !found.valid(),
                "model: removed lookup never exports a usable handle");
        }
    }
    GeometryCacheHandle registerId(std::uint64_t id)
    {
        GeometryCacheHandle output;
        const auto found = identities.find(id);
        const Check expected = found != identities.end() ? found->second.live ? Check::AlreadyRegistered : Check::Protected :
            identities.size() == limits.maxEntries ? Check::SlotsFull : Check::Ready;
        result(actual.registerResource(id, output), expected, "model: bounded logical registration");
        if (expected == Check::Ready)
        {
            std::size_t slot = 0;
            while (slot < limits.maxEntries && occupant(slot)) ++slot;
            need(output.slot == slot, "model: registration chooses first free owned slot");
            need(output.owner == owner && output.deviceEpoch == epoch && output.generation == generations[slot] + 1,
                "model: registration advances generation without aliasing");
            ++generations[slot];
            const GeometryCacheHandle expectedHandle{owner, epoch, static_cast<std::uint32_t>(slot), generations[slot]};
            identities.emplace(id, Entry{expectedHandle, true}); handles.push_back(expectedHandle);
            return expectedHandle;
        }
        need(expected == Check::AlreadyRegistered ? output == found->second.handle : !output.valid(),
            "model: duplicate or rejected registration output");
        return expected == Check::AlreadyRegistered ? found->second.handle : GeometryCacheHandle{};
    }
    GeometryCpuReservation reserve(GeometryCacheHandle handle, std::uint64_t count)
    {
        GeometryCpuReservation output; Check expected = status(handle);
        if (expected == Check::Ready)
            expected = !count || count == geometryCacheInvalid ? Check::InvalidArgument :
                count > limits.maxCpuBytes - bytes() ? Check::CpuBudgetExhausted :
                loans.size() == limits.maxCpuSnapshots ? Check::CpuSnapshotsFull : Check::Ready;
        result(actual.reserveCpu(handle, count, output), expected, "model: OLD plus NEW admission is bounded");
        if (expected == Check::Ready)
        {
            const GeometryCpuReservation value{owner, epoch, ++serial, handle, count};
            need(output == value, "model: reservation exact non-reused identity");
            loans.emplace(serial, value); oldLoans.push_back(value); peak = (std::max)(peak, bytes());
            return value;
        }
        need(!output.valid(), "model: failed reservation exports no ownership"); return {};
    }
    void release(GeometryCpuReservation token)
    {
        const auto found = loans.find(token.serial);
        const bool valid = found != loans.end() && found->second == token;
        result(actual.releaseCpu(token), valid ? Check::Ready : Check::InvalidArgument,
            "model: only exact outstanding reservation releases bytes");
        if (valid) loans.erase(found);
    }
    void replace(GeometryCpuReservation old, std::uint64_t count)
    {
        GeometryCpuReservation output;
        const auto found = loans.find(old.serial);
        Check expected = found != loans.end() && found->second == old ? status(old.handle) : Check::InvalidArgument;
        if (expected == Check::Ready)
            expected = !count ? Check::InvalidArgument : count > limits.maxCpuBytes - (bytes() - old.bytes) ?
                Check::CpuBudgetExhausted : Check::Ready;
        result(actual.replaceCpu(old, count, output), expected, "model: accounting replacement is transactional");
        if (expected == Check::Ready)
        {
            const GeometryCpuReservation value{owner, epoch, ++serial, old.handle, count};
            need(output == value, "model: replacement burns old reservation serial");
            loans.erase(found); loans.emplace(serial, value); oldLoans.push_back(value); peak = (std::max)(peak, bytes());
        }
        else need(!output.valid(), "model: rejected replacement does not create a token");
    }
    void upload(GeometryCacheHandle handle)
    {
        GeometryPhysicalUpload output; const auto expected = status(handle);
        result(actual.nextUpload(handle, output), expected, "model: upload requires live generation");
        if (expected == Check::Ready)
        {
            ++uploads; ++physical[handle.slot];
            need(output.resource == static_cast<std::uint64_t>(handle.slot) + 1 && output.revision == physical[handle.slot],
                "model: physical revision survives slot reuse");
        }
        else need(!output.valid(), "model: rejected upload cannot mint physical identity");
    }
    void remove(GeometryCacheHandle handle)
    {
        const auto expected = status(handle);
        result(actual.remove(handle), expected, "model: removal targets current live generation");
        if (expected == Check::Ready)
            for (auto& identity : identities) if (identity.second.handle == handle) identity.second.live = false;
    }
    void retire(GeometryCacheHandle handle)
    {
        Check expected = status(handle);
        if (expected == Check::Ready) expected = Check::Protected;
        else if (expected == Check::Removed)
        {
            const auto found = std::find_if(identities.begin(), identities.end(),
                [handle](const auto& identity) { return identity.second.handle == handle; });
            if (found != identities.end()) expected = std::any_of(loans.begin(), loans.end(),
                [handle](const auto& loan) { return loan.second.handle == handle; }) ? Check::Protected : Check::Ready;
        }
        result(actual.releaseRetired(handle), expected, "model: retiring slot cannot bypass old and new CPU owners");
        if (expected == Check::Ready)
            for (auto it = identities.begin(); it != identities.end(); ++it)
                if (it->second.handle == handle) { identities.erase(it); break; }
    }
    void probe(GeometryCacheHandle handle)
    {
        auto wrong = handle; wrong.owner ^= (1ull << 60);
        result(actual.validate(wrong), Check::OwnerMismatch, "model: foreign owner is rejected");
        wrong = handle; wrong.deviceEpoch ^= (1ull << 61);
        result(actual.validate(wrong), Check::StaleEpoch, "model: stale epoch is rejected");
        wrong = handle; wrong.generation = generations[handle.slot] + 77;
        result(actual.validate(wrong), Check::StaleHandle, "model: stale generation is rejected");
        result(actual.validate(handle), status(handle), "model: historical handle validity follows lifetime");
    }
};

void overlapAndReuse()
{
    Model model(1, {1, 3, 100});
    const auto first = model.registerId(41); model.probe(first); model.upload(first);
    const auto old = model.reserve(first, 60); model.reserve(first, 50); model.verify();
    const auto newer = model.reserve(first, 40); model.remove(first); model.retire(first); model.verify();
    model.release(old); model.retire(first); model.verify();
    need(model.actual.stats().cpuBytes == 40, "overlap: old retirement cannot release new ownership");
    model.release(newer); model.retire(first); model.release(old); model.verify();
    for (std::uint64_t id = 1000; id < 1096; ++id)
    {
        const auto live = model.registerId(id); model.upload(live); model.upload(live);
        model.probe(first); model.remove(live); model.retire(live); model.verify();
    }
    need(model.actual.stats().physicalUploadsIssued == 193 && model.physical[0] == 193,
        "reuse: 96 identities do not reset physical revision or exhaust resource keys");
    Model quota(2, {2, 1, 100}); const auto h = quota.registerId(90);
    const auto loan = quota.reserve(h, 30); quota.reserve(h, 1); quota.replace(loan, 50);
    quota.release(loan); quota.verify();
    while (!quota.loans.empty()) quota.release(quota.loans.begin()->second);
    quota.remove(h); quota.retire(h); quota.verify();
}

void stress(std::uint64_t seed, GeometryCachePolicyLimits limits)
{
    Model model(seed, limits); Random random{seed};
    model.registerId(1);
    for (unsigned step = 0; step < 4096; ++step)
    {
        ++steps;
        const auto op = random.pick(100);
        const auto handle = model.handles[random.pick(model.handles.size())];
        if (op < 24) model.registerId(static_cast<std::uint64_t>(random.pick(limits.maxEntries * 3)) + 1);
        else if (op < 44) model.reserve(handle, random.pick(10) == 0 ? 0 : static_cast<std::uint64_t>(random.pick(65)) + 1);
        else if (op < 62)
        {
            if (!model.loans.empty() && random.pick(4) != 0)
            {
                auto loan = model.loans.begin();
                std::advance(loan, static_cast<std::ptrdiff_t>(random.pick(model.loans.size()))); model.release(loan->second);
            }
            else if (!model.oldLoans.empty()) model.release(model.oldLoans[random.pick(model.oldLoans.size())]);
        }
        else if (op < 72) model.remove(handle);
        else if (op < 82) model.retire(handle);
        else if (op < 90) model.upload(handle);
        else if (op < 96 && !model.oldLoans.empty())
            model.replace(model.oldLoans[random.pick(model.oldLoans.size())], random.pick(97));
        else model.probe(handle);
        model.verify();
    }
    while (!model.loans.empty()) model.release(model.loans.begin()->second);
    for (const auto handle : model.handles)
    {
        if (model.status(handle) == Check::Ready) model.remove(handle);
        if (model.status(handle) == Check::Removed) model.retire(handle);
    }
    model.verify();
    need(model.actual.stats().freeSlots == limits.maxEntries && model.actual.stats().cpuBytes == 0,
        "model: final drain returns every slot and byte");
}
}

int main()
{
    overlapAndReuse();
    constexpr std::array<std::uint64_t, 8> seeds{1, 7, 19, 43, 101, 1009, 65537, 0x123456789abcdefull};
    constexpr std::array<GeometryCachePolicyLimits, 8> capacities{{{1, 2, 80}, {2, 3, 100}, {3, 4, 160}, {5, 7, 240},
        {8, 16, 512}, {16, 32, 1024}, {32, 64, 2048}, {32, 128, 4096}}};
    for (std::size_t i = 0; i < seeds.size(); ++i) stress(seeds[i], capacities[i]);
    std::printf("%llu checks, %llu failures; %llu model steps, 8 seeds, 96 sequential identities\n",
        static_cast<unsigned long long>(checks), static_cast<unsigned long long>(failures), static_cast<unsigned long long>(steps));
    return failures ? 1 : 0;
}
