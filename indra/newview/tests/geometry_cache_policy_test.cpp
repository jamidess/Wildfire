// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Standalone metadata-policy regression. No graphics API, GPU or viewer.
#define FIREDODO_GEOMETRY_CACHE_POLICY_TEST_HOOKS
#include "../firedodo_native_geometry_cache_policy.h"

#include <cstdio>
#include <cstring>
#include <type_traits>

namespace firedodo_native
{
// Only this CPU fixture may put otherwise unreachable counters near exhaustion.
struct GeometryCachePolicyTestAccess
{
    static void slotCounters(GeometryCachePolicy& policy, std::size_t index,
        std::uint64_t generation, std::uint64_t physical) noexcept
    { policy.mSlots[index].generation = generation; policy.mSlots[index].physicalRevision = physical; }
    static void reservationCounter(GeometryCachePolicy& policy, std::uint64_t serial) noexcept
    { policy.mLastReservation = serial; }
};
}

namespace
{
using namespace firedodo_native;
using Check = GeometryCachePolicyCheck;
unsigned checks = 0, failures = 0;
void require(bool condition, const char* label)
{
    ++checks;
    if (!condition) { ++failures; std::fprintf(stderr, "FAIL: %s\n", label); }
}
GeometryCachePolicyLimits limits(std::size_t entries = 2, std::size_t snapshots = 4, std::uint64_t bytes = 100)
{ return {entries, snapshots, bytes}; }
bool sameAccounting(const GeometryCachePolicyStats& a, const GeometryCachePolicyStats& b)
{
    return a.cpuBytes == b.cpuBytes && a.cpuSnapshots == b.cpuSnapshots && a.peakCpuBytes == b.peakCpuBytes &&
        a.physicalUploadsIssued == b.physicalUploadsIssued && a.liveSlots == b.liveSlots &&
        a.retiringSlots == b.retiringSlots && a.freeSlots == b.freeSlots && a.exhaustedSlots == b.exhaustedSlots;
}

void admissionAndIdentity()
{
    GeometryCachePolicy policy;
    GeometryCacheHandle a; GeometryCpuReservation reservation; GeometryPhysicalUpload upload;
    require(!a.valid() && !reservation.valid() && !upload.valid(), "default tokens invalid");
    require(policy.registerResource(1, a) == Check::NotCreated, "uncreated registration rejected");
    require(policy.nextUpload(a, upload) == Check::NotCreated, "uncreated upload rejected");
    require(policy.reserveCpu(a, 1, reservation) == Check::NotCreated, "uncreated reservation rejected");
    require(policy.slot(0).state == GeometryCacheSlotState::Invalid && policy.stats().freeSlots == 0,
        "uncreated metadata does not advertise slots");
    require(policy.create(0, 2) == Check::InvalidArgument && !policy.created(), "zero owner rejected without creation");
    require(policy.create(geometryCacheInvalid, 2) == Check::InvalidArgument, "reserved owner rejected");
    require(policy.create(3, 0) == Check::InvalidArgument, "zero epoch rejected");
    require(policy.create(3, geometryCacheInvalid) == Check::InvalidArgument, "reserved epoch rejected");
    require(policy.create(3, 2, limits(0)) == Check::InvalidArgument, "zero slots rejected");
    require(policy.create(3, 2, limits(33)) == Check::InvalidArgument, "unbounded slots rejected");
    require(policy.create(3, 2, limits(1, 0)) == Check::InvalidArgument, "zero snapshot capacity rejected");
    require(policy.create(3, 2, limits(1, 129)) == Check::InvalidArgument, "unbounded snapshot capacity rejected");
    require(policy.create(3, 2, limits(1, 1, 0)) == Check::InvalidArgument, "zero byte budget rejected");
    require(policy.create(3, 2, limits(1, 1, geometryCacheInvalid)) == Check::InvalidArgument, "reserved byte budget rejected");
    require(policy.create(3, 2, limits()) == Check::Ready, "create valid policy");
    require(policy.limits().maxEntries == 2 && policy.stats().freeSlots == 2, "configured capacity honored");
    require(policy.create(8, 9, limits(1)) == Check::AlreadyCreated, "owner cannot silently reset or rearm");
    require(policy.registerResource(0, a) == Check::InvalidArgument && !a.valid(), "zero logical identity rejected");
    require(policy.registerResource(geometryCacheInvalid, a) == Check::InvalidArgument, "reserved logical identity rejected");
    require(policy.registerResource(40, a) == Check::Ready && a.valid() && a.slot == 0 && a.generation == 1,
        "first registered handle identifies slot and generation");
    const auto original = a;
    GeometryCacheHandle alias;
    require(policy.registerResource(40, alias) == Check::AlreadyRegistered && alias == original,
        "live duplicate registration preserves exact handle");
    require(policy.resource(original) == 40 && policy.lookupResource(40, alias) == Check::Ready && alias == original,
        "lookup requires exact live resource binding");
    require(policy.registerResource(41, alias) == Check::Ready && alias.slot == 1, "second slot allocated");
    GeometryPhysicalUpload physicalA, physicalB;
    require(policy.nextUpload(original, physicalA) == Check::Ready && policy.nextUpload(alias, physicalB) == Check::Ready &&
        physicalA.resource == 1 && physicalB.resource == 2 && physicalA.revision == 1 && physicalB.revision == 1,
        "physical resource keys distinguish independent per slot revision counters");
    GeometryCacheHandle rejected = original;
    require(policy.registerResource(42, rejected) == Check::SlotsFull && !rejected.valid(), "full live pool is typed pressure");
    auto wrong = original; wrong.owner = 88;
    require(policy.validate(wrong) == Check::OwnerMismatch, "wrong owner rejected");
    wrong = original; wrong.deviceEpoch = 1;
    require(policy.validate(wrong) == Check::StaleEpoch, "old device epoch rejected");
    wrong = original; ++wrong.generation;
    require(policy.validate(wrong) == Check::StaleHandle, "unknown generation rejected");
    wrong = original; wrong.slot = 2;
    require(policy.validate(wrong) == Check::InvalidArgument, "out of bounds slot rejected");
    wrong = original; wrong.generation = geometryCacheInvalid;
    require(policy.validate(wrong) == Check::InvalidArgument, "reserved generation rejected");
    std::uint64_t resource = 99;
    require(policy.resource(wrong, resource) == Check::InvalidArgument && resource == 0, "invalid lookup clears output");
    require(policy.lookupResource(999, rejected) == Check::NotRegistered && !rejected.valid(), "unknown resource explicit");
    require(policy.releaseRetired(original) == Check::Protected, "live slot never freed as retired");
    require(policy.slot(0).handle == original && policy.slot(2).state == GeometryCacheSlotState::Invalid,
        "slot telemetry reports exact live metadata and bounds");
}

void snapshotReservations()
{
    GeometryCachePolicy policy; GeometryCacheHandle h;
    require(policy.create(11, 12, limits(1, 2, 10)) == Check::Ready, "create reservation budget");
    require(policy.registerResource(1, h) == Check::Ready, "register reservation owner");
    GeometryCpuReservation a, b, output;
    require(policy.reserveCpu(h, 0, output) == Check::InvalidArgument && !output.valid(), "zero snapshot size rejected");
    require(policy.reserveCpu(h, geometryCacheInvalid, output) == Check::InvalidArgument, "reserved snapshot size rejected");
    require(policy.reserveCpu(h, 8, a) == Check::Ready, "account first owned snapshot");
    require(policy.reserveCpu(h, 2, b) == Check::Ready, "exact byte and count ceiling allowed");
    require(policy.stats().cpuBytes == 10 && policy.stats().cpuSnapshots == 2 && policy.slot(0).cpuBytes == 10,
        "per slot and global accounting include all snapshots");
    const auto full = policy.stats();
    require(policy.reserveCpu(h, 1, output) == Check::CpuBudgetExhausted && !output.valid(), "byte pressure is explicit");
    require(sameAccounting(full, policy.stats()), "rejected reserve changes no accounting");
    require(policy.replaceCpu(a, 11, output) == Check::CpuBudgetExhausted && !output.valid(), "replacement over budget rejected atomically");
    require(sameAccounting(full, policy.stats()), "failed replacement leaves old reservation alive");
    require(policy.replaceCpu(a, 0, output) == Check::InvalidArgument, "zero replacement rejected");
    require(policy.replaceCpu(a, geometryCacheInvalid, output) == Check::InvalidArgument, "reserved replacement size rejected");
    require(policy.replaceCpu(a, 4, output) == Check::Ready && output.serial > a.serial, "replacement mints fresh exact token");
    require(policy.stats().cpuBytes == 6 && policy.stats().cpuSnapshots == 2 && policy.stats().peakCpuBytes == 10,
        "replace changes accounted bytes without adding snapshot");
    require(policy.releaseCpu(a) == Check::InvalidArgument, "old replaced token cannot release new payload");
    require(policy.reserveCpu(h, 1, a) == Check::CpuSnapshotsFull && !a.valid(), "snapshot count pressure independent of bytes");
    auto forged = output; ++forged.bytes;
    require(policy.releaseCpu(forged) == Check::InvalidArgument, "forged byte count cannot underflow accounting");
    forged = output; ++forged.serial;
    require(policy.releaseCpu(forged) == Check::InvalidArgument, "wrong reservation serial rejected");
    forged = output; ++forged.handle.generation;
    require(policy.releaseCpu(forged) == Check::InvalidArgument, "wrong generation cannot release snapshot");
    forged = output; ++forged.owner;
    require(policy.releaseCpu(forged) == Check::InvalidArgument, "foreign reservation rejected");
    require(policy.stats().cpuBytes == 6 && policy.stats().cpuSnapshots == 2, "forged reservations never mutate totals");
    require(policy.remove(h) == Check::Ready && policy.isRetiring(h), "logical remove starts retirement");
    require(policy.slot(0).state == GeometryCacheSlotState::Retiring && policy.slot(0).handle == h &&
        policy.slot(0).resource == 1 && policy.slot(0).cpuSnapshots == 2 && policy.slot(0).cpuBytes == 6,
        "retiring slot metadata keeps exact identity and owned snapshot accounting");
    require(policy.validate(h) == Check::Removed && policy.resource(h) == 0, "removed handle unavailable immediately");
    GeometryCacheHandle duplicate;
    require(policy.lookupResource(1, duplicate) == Check::Removed && !duplicate.valid(), "resource lookup observes logical remove");
    require(policy.registerResource(1, duplicate) == Check::Protected, "same resource cannot bypass retiring slot");
    require(policy.releaseRetired(h) == Check::Protected, "CPU owned snapshots prevent slot reuse");
    require(policy.reserveCpu(h, 1, a) == Check::Removed, "no new CPU admission after remove");
    GeometryCpuReservation replaced;
    require(policy.replaceCpu(output, 1, replaced) == Check::Removed && !replaced.valid(), "no replaced admission after remove");
    require(policy.releaseCpu(output) == Check::Ready && policy.releaseCpu(b) == Check::Ready,
        "rollback remains legal after remove");
    require(policy.releaseCpu(output) == Check::InvalidArgument, "duplicate rollback rejected");
    require(policy.releaseRetired(h) == Check::Ready && policy.releaseRetired(h) == Check::Removed,
        "explicit wrapper retirement releases slot once");
    require(policy.stats().freeSlots == 1 && policy.stats().cpuBytes == 0 && policy.stats().cpuSnapshots == 0,
        "all snapshot accounting balances");
}

void physicalSlotsAcrossLogicalChurn()
{
    GeometryCachePolicy policy;
    require(policy.create(21, 22, limits(1)) == Check::Ready, "create one physical slot");
    GeometryCacheHandle previous;
    std::uint64_t lastPhysical = 0;
    for (std::uint64_t resource = 1; resource <= 96; ++resource)
    {
        GeometryCacheHandle handle; GeometryPhysicalUpload first, second;
        require(policy.registerResource(resource, handle) == Check::Ready, "sequential logical resource admitted");
        require(handle.slot == 0 && handle.generation == resource, "logical slot generation grows without extra slot");
        if (previous.valid())
        {
            require(policy.validate(previous) == Check::StaleHandle && policy.remove(previous) == Check::StaleHandle,
                "old logical handle cannot remove reused slot");
            require(policy.releaseRetired(previous) == Check::StaleHandle, "old retirement cannot release new generation");
        }
        require(policy.nextUpload(handle, first) == Check::Ready && first.resource == 1 && first.revision == lastPhysical + 1,
            "fixed physical resource key and monotonic revision survive identity churn");
        // A failed wrapper capture/enqueue burns first.revision: no rollback.
        require(policy.nextUpload(handle, second) == Check::Ready && second.revision == first.revision + 1,
            "failed upload admission never recycles a physical revision");
        lastPhysical = second.revision;
        require(policy.remove(handle) == Check::Ready, "remove sequential identity");
        require(policy.nextUpload(handle, first) == Check::Removed && !first.valid(), "removed identity cannot mint upload");
        require(policy.releaseRetired(handle) == Check::Ready, "wrapper explicitly proves no GPU or CPU users before reuse");
        previous = handle;
    }
    require(lastPhysical == 192 && policy.stats().physicalUploadsIssued == 192 && policy.stats().freeSlots == 1,
        "more than old 32 identity watermark fits one physical resource key");
}

void overflowAndHardBounds()
{
    GeometryCachePolicy policy; GeometryCacheHandle h; GeometryPhysicalUpload upload;
    require(policy.create(31, 32, limits(1)) == Check::Ready, "create generation exhaustion fixture");
    GeometryCachePolicyTestAccess::slotCounters(policy, 0, geometryCacheInvalid - 1, 0);
    require(policy.registerResource(1, h) == Check::Overflow && !h.valid(), "generation sentinel never wrapped or minted");
    require(policy.stats().exhaustedSlots == 1 && policy.stats().liveSlots == 0, "generation exhaustion reported explicitly");
    GeometryCachePolicy lastGeneration;
    require(lastGeneration.create(33, 34, limits(2)) == Check::Ready, "create generation boundary and spare slot");
    GeometryCachePolicyTestAccess::slotCounters(lastGeneration, 0, geometryCacheInvalid - 2, 5);
    require(lastGeneration.registerResource(1, h) == Check::Ready && h.generation == geometryCacheInvalid - 1,
        "last valid generation before sentinel remains admissible");
    require(lastGeneration.remove(h) == Check::Ready && lastGeneration.releaseRetired(h) == Check::Ready,
        "last generation retires without wrapping");
    require(lastGeneration.registerResource(2, h) == Check::Ready && h.slot == 1,
        "exhausted slot does not starve another free bounded slot");
    require(lastGeneration.stats().exhaustedSlots == 1 && lastGeneration.stats().liveSlots == 1,
        "exhaustion and live capacity are reported separately");
    GeometryCachePolicy physical;
    require(physical.create(41, 42, limits(1)) == Check::Ready, "create physical exhaustion fixture");
    GeometryCachePolicyTestAccess::slotCounters(physical, 0, 0, geometryCacheInvalid - 2);
    require(physical.registerResource(1, h) == Check::Ready, "last valid physical revision remains admissible");
    require(physical.nextUpload(h, upload) == Check::Ready && upload.revision == geometryCacheInvalid - 1,
        "last physical revision before sentinel is valid");
    const auto before = physical.stats();
    require(physical.nextUpload(h, upload) == Check::Overflow && !upload.valid(), "physical counter cannot wrap");
    require(sameAccounting(before, physical.stats()) && physical.validate(h) == Check::Ready,
        "overflow does not invalidate otherwise readable logical handle");
    require(physical.remove(h) == Check::Ready && physical.releaseRetired(h) == Check::Ready, "exhausted physical slot retires");
    require(physical.registerResource(2, h) == Check::Overflow, "reused logical generation cannot reset exhausted physical counter");
    GeometryCachePolicy snapshots;
    require(snapshots.create(51, 52, limits(1, 3, 10)) == Check::Ready, "create reservation exhaustion fixture");
    require(snapshots.registerResource(1, h) == Check::Ready, "register reservation exhaustion owner");
    GeometryCachePolicyTestAccess::reservationCounter(snapshots, geometryCacheInvalid - 2);
    GeometryCpuReservation a, b;
    require(snapshots.reserveCpu(h, 1, a) == Check::Ready && a.serial == geometryCacheInvalid - 1, "last reservation serial is valid");
    const auto saved = snapshots.stats();
    require(snapshots.reserveCpu(h, 1, b) == Check::Overflow && !b.valid(), "reservation exhaustion is typed");
    require(snapshots.replaceCpu(a, 2, b) == Check::Overflow && !b.valid(), "replacement cannot reuse reservation serial");
    require(sameAccounting(saved, snapshots.stats()) && snapshots.releaseCpu(a) == Check::Ready,
        "counter exhaustion preserves rollback of existing reservation");
    GeometryCachePolicy full;
    require(full.create(61, 62, limits(32, 128, 1024)) == Check::Ready, "hard fixed capacities admitted");
    std::array<GeometryCacheHandle, 32> handles{};
    std::array<GeometryCpuReservation, 128> reservations{};
    for (std::size_t i = 0; i < handles.size(); ++i)
        require(full.registerResource(i + 1, handles[i]) == Check::Ready, "all hard bounded logical slots usable");
    require(full.registerResource(33, h) == Check::SlotsFull, "33rd logical resource never overflows fixed storage");
    for (std::size_t i = 0; i < reservations.size(); ++i)
        require(full.reserveCpu(handles[i % handles.size()], 1, reservations[i]) == Check::Ready, "all 128 CPU snapshot records usable");
    require(full.reserveCpu(handles[0], 1, a) == Check::CpuSnapshotsFull, "129th snapshot rejected despite free bytes");
    for (const auto& reservation : reservations)
        require(full.releaseCpu(reservation) == Check::Ready, "all bounded snapshot reservations roll back");
    require(full.stats().cpuSnapshots == 0 && full.stats().cpuBytes == 0, "hard capacity rollback leaves no accounting debt");
}
}

int main()
{
    static_assert(!std::is_copy_constructible_v<firedodo_native::GeometryCachePolicy> &&
        !std::is_move_constructible_v<firedodo_native::GeometryCachePolicy>, "Owner metadata cannot be forked");
    admissionAndIdentity(); snapshotReservations(); physicalSlotsAcrossLogicalChurn(); overflowAndHardBounds();
    require(std::strcmp(firedodo_native::geometryCachePolicyCheckName(Check::CpuBudgetExhausted), "CpuBudgetExhausted") == 0,
        "typed diagnostics remain explicit");
    std::printf("Geometry cache policy CPU: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
